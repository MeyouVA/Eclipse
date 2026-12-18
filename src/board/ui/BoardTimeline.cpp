#include "board/ui/BoardTimeline.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/model/BoardProject.h"

#include <QCursor>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QToolTip>
#include <cmath>
#include <limits>

namespace {
constexpr int rulerHeight = 25;
constexpr int panelHeight = 44;
constexpr int audioHeight = 29;
constexpr int minimumGutter = 65;
constexpr int rulerInset = 6;
}

BoardTimeline::BoardTimeline(QWidget* parent) : QAbstractScrollArea(parent)
{
    setObjectName(QStringLiteral("BoardTimeline"));
    setAccessibleName(tr("Timeline"));
    setToolTip(tr("Click or drag to scrub. Drag the right edge of a panel to change its duration."));
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    setMinimumHeight(125);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        hidePanelToolTip();
        updateResizeCursor(m_resizeHover);
        viewport()->update();
    });
}

void BoardTimeline::setOverviewRail(bool compact)
{
    QString const sheet = compact ? QStringLiteral("QAbstractScrollArea#BoardTimeline { border: none; }") : QString();
    if (styleSheet() != sheet)
        setStyleSheet(sheet);
    // The compact rail still fits the ruler, both tracks and the scrollbar.
    setMinimumHeight(compact ? rulerHeight + panelHeight + audioHeight + horizontalScrollBar()->sizeHint().height() : 125);
}

void BoardTimeline::setProject(BoardProject const& project)
{
    hidePanelToolTip();
    if (m_resizing.first >= 0) {
        m_resizing = {-1, -1};
        m_resizeHover = {-1, -1};
    }
    m_spans = project.spans();
    m_cameraKeys.clear();
    m_panelLabels.clear();
    m_panelLabels.reserve(m_spans.size());
    for (auto const& span : m_spans) {
        auto const& shot = project.shots[span.shot];
        auto const& panel = shot.panels[span.panel];
        QString const name = panel.name.trimmed();
        m_panelLabels.append(tr("%1 · %2").arg(shot.name, name.isEmpty() ? QString::number(span.panel + 1) : name));
        for (auto const& key : panel.camera)
            m_cameraKeys.append(span.start + key.frame);
    }
    m_sound = project.sound;
    m_startFrame = project.startFrame;
    m_dissolves.clear();
    for (auto const& shot : project.shots)
        m_dissolves.push_back(shot.dissolve);
    m_length = m_spans.isEmpty() ? 0 : m_spans.last().start + m_spans.last().length;
    m_frame = std::clamp(m_frame, 0, std::max(0, m_length - 1));
    updateFrameDescription();
    updateScrollBar();
    updateResizeCursor(m_resizeHover);
    viewport()->update();
}

BoardSpan const* BoardTimeline::spanAt(int frame) const
{
    if (frame < 0 || frame >= m_length)
        return nullptr;
    auto const after = std::upper_bound(m_spans.cbegin(), m_spans.cend(), frame,
        [](int at, BoardSpan const& span) { return at < span.start; });
    return &*std::prev(after);
}

int BoardTimeline::panelStart(int shot, int panel) const
{
    auto const address = qMakePair(shot, panel);
    auto const found = std::lower_bound(m_spans.cbegin(), m_spans.cend(), address,
        [](BoardSpan const& span, QPair<int, int> const& target) { return qMakePair(span.shot, span.panel) < target; });
    return found == m_spans.cend() || qMakePair(found->shot, found->panel) != address ? -1 : found->start;
}

void BoardTimeline::setFrame(int frame, bool follow)
{
    m_frame = std::clamp(frame, 0, std::max(0, m_length - 1));
    updateFrameDescription();
    if (follow)
        revealCurrentFrame();
    viewport()->update();
}

void BoardTimeline::revealCurrentFrame()
{
    auto* const rail = horizontalScrollBar();
    int const first = rail->value();
    int const count = visibleFrames();
    if (m_frame < first)
        rail->setValue(m_frame);
    else if (qint64(m_frame) >= qint64(first) + count)
        rail->setValue(m_frame - count + 1);
}

void BoardTimeline::zoom(int direction)
{
    hidePanelToolTip();
    m_scale = std::clamp(m_scale * (direction > 0 ? 1.5 : 1.0 / 1.5), 0.1, 30.0);
    updateScrollBar();
    setFrame(m_frame, true);
    updateResizeCursor(m_resizeHover);
}

QString BoardTimeline::frameLabel(int frame) const { return tr("Frame %1").arg(BoardFrameNumbers::display(m_startFrame, frame)); }

void BoardTimeline::updateFrameDescription()
{
    QString const label = m_length > 0 ? frameLabel(m_frame) : QString();
    if (accessibleDescription() != label)
        setAccessibleDescription(label);
}

int BoardTimeline::rulerGutter() const
{
    if (!m_length)
        return minimumGutter;
    int const width = viewport()->fontMetrics().horizontalAdvance(frameLabel(m_length - 1));
    return std::max(minimumGutter, width + 2 * rulerInset);
}

double BoardTimeline::xAt(qint64 frame, int gutter) const
{
    return gutter + double(frame - horizontalScrollBar()->value()) * m_scale;
}

int BoardTimeline::frameAt(double x, int gutter) const
{
    double const frame = horizontalScrollBar()->value() + std::floor((x - gutter) / m_scale);
    return int(std::clamp(frame, 0.0, double(std::max(0, m_length - 1))));
}

int BoardTimeline::visibleFrames() const { return std::max(1, int((viewport()->width() - rulerGutter()) / m_scale)); }

void BoardTimeline::updateScrollBar()
{
    horizontalScrollBar()->setPageStep(visibleFrames());
    horizontalScrollBar()->setRange(0, std::max(0, m_length - visibleFrames()));
}

void BoardTimeline::resizeEvent(QResizeEvent* event)
{
    hidePanelToolTip();
    int const oldWidth = event->oldSize().width();
    int const newWidth = event->size().width();
    int const gutter = rulerGutter();
    double const priorX = xAt(m_frame, gutter);
    // Only keep a visible playhead in view. A deliberate pan away should survive a resize.
    bool const keepVisible = m_length > 0 && m_resizing.first < 0 && newWidth < oldWidth && newWidth > gutter
        && priorX >= gutter && priorX < oldWidth && viewport()->isVisible() && !viewport()->visibleRegion().isEmpty();

    QAbstractScrollArea::resizeEvent(event);
    updateScrollBar();
    if (keepVisible && xAt(m_frame, gutter) >= newWidth)
        revealCurrentFrame();
    updateResizeCursor(m_resizeHover);
}

void BoardTimeline::hidePanelToolTip()
{
    if (!m_panelToolTip.isEmpty() && QToolTip::text() == m_panelToolTip)
        QToolTip::hideText();
    m_panelToolTip.clear();
}

bool BoardTimeline::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::ToolTip) {
        auto const* help = static_cast<QHelpEvent const*>(event);
        QPoint const pos = help->pos();
        int const gutter = rulerGutter();
        QRect const track(gutter, rulerHeight + 3, viewport()->width() - gutter, panelHeight - 6);
        // The scrub action clamps empty space to the last frame; help must not do that.
        if (m_resizing.first < 0 && track.contains(pos) && pos.x() < xAt(m_length, gutter)) {
            if (auto const* span = spanAt(frameAt(pos.x(), gutter))) {
                int const left = int(std::ceil(std::max(double(gutter), xAt(span->start, gutter))));
                int const right = int(std::ceil(std::min(double(viewport()->width()),
                    xAt(qint64(span->start) + span->length, gutter))));
                QRect const panel(left, track.y(), right - left, track.height());
                if (panel.contains(pos)) {
                    QString const frames = span->length == 1 ? frameLabel(span->start)
                        : tr("Frames %1\u2013%2 (%3 frames)").arg(BoardFrameNumbers::display(m_startFrame, span->start))
                            .arg(BoardFrameNumbers::display(m_startFrame, qint64(span->start) + span->length - 1)).arg(span->length);
                    m_panelToolTip = QStringLiteral("<qt>%1<br>%2</qt>")
                        .arg(m_panelLabels[span - m_spans.constData()].toHtmlEscaped(), frames.toHtmlEscaped());
                    QToolTip::showText(help->globalPos(), m_panelToolTip, viewport(), panel);
                    return true;
                }
            }
        }
        hidePanelToolTip();
    } else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide || event->type() == QEvent::Move
        || event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange) {
        hidePanelToolTip();
        updateResizeCursor({-1, -1});
    }
    return QAbstractScrollArea::viewportEvent(event);
}

void BoardTimeline::paintEvent(QPaintEvent*)
{
    QPainter painter(viewport());
    QRect const area = viewport()->rect();
    auto const colors = palette();
    QColor const base = colors.base().color();
    QColor const inactive = base.lightnessF() < 0.5 ? base.lighter(180) : base.darker(118);
    painter.fillRect(area, colors.base());
    painter.fillRect(0, 0, area.width(), rulerHeight, colors.alternateBase());
    painter.fillRect(0, rulerHeight + panelHeight, area.width(), audioHeight, colors.alternateBase());
    painter.setPen(colors.text().color());
    if (m_length > 0)
        painter.drawText(rulerInset, 16, frameLabel(m_frame));
    painter.drawText(6, rulerHeight + 25, tr("Panels"));
    painter.drawText(6, rulerHeight + panelHeight + 19, tr("Sound"));
    int const gutter = rulerGutter();
    painter.setClipRect(QRect(gutter, 0, std::max(0, area.width() - gutter), area.height()));
    int const first = horizontalScrollBar()->value();
    QString const lastNumber = QString::number(BoardFrameNumbers::display(m_startFrame, m_length - 1));
    int const tickSpacing = std::max(68, painter.fontMetrics().horizontalAdvance(lastNumber) + 10);
    int const step = std::max(1, int(std::ceil(tickSpacing / m_scale)));
    for (qint64 at = (first / step) * qint64(step); at < m_length && xAt(at, gutter) < area.width(); at += step) {
        double const x = xAt(at, gutter);
        painter.drawLine(QLineF(x, rulerHeight - 5, x, rulerHeight));
        painter.drawText(QPointF(x + 3, 15), QString::number(BoardFrameNumbers::display(m_startFrame, at)));
    }
    if (auto const* start = spanAt(first))
        for (auto const* span = start; span != m_spans.constData() + m_spans.size() && xAt(span->start, gutter) < area.width(); ++span) {
            double const left = std::max(double(gutter), xAt(span->start, gutter));
            int const length = qMakePair(span->shot, span->panel) == m_resizing ? m_resizeLength : span->length;
            double const right = std::min(double(area.width()), xAt(qint64(span->start) + length, gutter));
            QRectF const rect(left, rulerHeight + 3, std::max(1.0, right - left - 1.0), panelHeight - 6);
            bool const selected = m_frame >= span->start && m_frame - span->start < span->length;
            painter.fillRect(rect, selected ? colors.highlight() : QBrush(inactive));
            if (span->panel == 0 && span->shot > 0 && m_dissolves[span->shot] > 0) {
                double const end = xAt(span->start + std::min(span->length, m_dissolves[span->shot]), gutter);
                painter.fillRect(QRectF(rect.left(), rect.top(), std::max(0.0, std::min(end, rect.right()) - rect.left()), 4),
                                 QColor(221, 168, 80));
            }
            painter.setPen((selected ? colors.highlightedText() : colors.text()).color());
            painter.drawText(rect.adjusted(5, 0, -3, 0), Qt::AlignVCenter,
                painter.fontMetrics().elidedText(tr("%1   %2f").arg(m_panelLabels[span - m_spans.constData()])
                    .arg(length), Qt::ElideRight, std::max(0, int(rect.width()) - 8)));
        }
    if (!m_sound.asset.isEmpty()) {
        double const left = std::max(double(gutter), xAt(m_sound.start, gutter));
        double const right = std::min(double(area.width()), xAt(std::min(m_length, m_sound.start + m_sound.length), gutter));
        if (right > left) {
            QRectF const clip(left, rulerHeight + panelHeight + 3, right - left - 1, audioHeight - 6);
            painter.fillRect(clip, m_sound.muted ? inactive : QColor(37, 117, 99));
            painter.setPen(m_sound.muted ? colors.text().color() : QColor(Qt::white));
            painter.drawText(clip.adjusted(5, 0, -3, 0), Qt::AlignVCenter,
                painter.fontMetrics().elidedText(m_sound.name, Qt::ElideRight, std::max(0, int(clip.width()) - 8)));
        }
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(95, 192, 245));
    auto const firstKey = std::lower_bound(m_cameraKeys.cbegin(), m_cameraKeys.cend(), first);
    for (auto key = firstKey; key != m_cameraKeys.cend() && xAt(*key, gutter) < area.width(); ++key) {
        double const x = xAt(*key, gutter);
        double const y = rulerHeight + panelHeight - 8;
        painter.drawPolygon(QPolygonF(QList<QPointF>{{x, y - 4}, {x + 4, y}, {x, y + 4}, {x - 4, y}}));
    }
    if (m_length > 0) {
        painter.setPen(QColor(246, 115, 80));
        double const x = xAt(m_frame, gutter);
        painter.drawLine(QLineF(x, 0, x, area.height()));
    }
    if (m_resizing.first >= 0) {
        double const edge = xAt(qint64(m_resizeStart) + m_resizeLength, gutter);
        painter.setPen(colors.highlight().color());
        painter.drawLine(QLineF(edge, rulerHeight, edge, rulerHeight + panelHeight));
    }
}

BoardSpan const* BoardTimeline::resizeEdgeAt(QPointF pos, int gutter) const
{
    if (pos.x() < gutter || pos.y() < rulerHeight || pos.y() >= rulerHeight + panelHeight)
        return nullptr;
    auto const* span = spanAt(frameAt(pos.x(), gutter));
    return span && m_scale * span->length >= 12 && std::abs(xAt(span->start + span->length, gutter) - pos.x()) <= 6
        ? span : nullptr;
}

void BoardTimeline::updateResizeCursor(QPointF pos)
{
    m_resizeHover = pos;
    bool const resize = m_resizing.first >= 0 || (viewport()->isEnabled() && QRectF(viewport()->rect()).contains(pos)
        && resizeEdgeAt(pos, rulerGutter()));
    bool const showing = viewport()->testAttribute(Qt::WA_SetCursor) && viewport()->cursor().shape() == Qt::SizeHorCursor;
    if (resize && !showing)
        viewport()->setCursor(Qt::SizeHorCursor);
    else if (!resize && showing)
        viewport()->unsetCursor();
}

void BoardTimeline::mousePressEvent(QMouseEvent* event)
{
    int const gutter = rulerGutter();
    if (event->button() != Qt::LeftButton || m_length == 0 || event->position().x() < gutter)
        return;
    int const frame = frameAt(event->position().x(), gutter);
    if (auto const* span = resizeEdgeAt(event->position(), gutter)) {
        m_resizing = {span->shot, span->panel};
        m_resizeStart = span->start;
        m_resizeLength = span->length;
    }
    updateResizeCursor({-1, -1});
    emit seek(frame);
}

void BoardTimeline::mouseMoveEvent(QMouseEvent* event)
{
    if (!(event->buttons() & Qt::LeftButton)) {
        updateResizeCursor(event->buttons() == Qt::NoButton ? event->position() : QPointF(-1, -1));
        return;
    }
    int const gutter = rulerGutter();
    if (m_resizing.first >= 0) {
        double const edge = horizontalScrollBar()->value() + (event->position().x() - gutter) / m_scale;
        m_resizeLength = int(std::clamp(std::round(edge - m_resizeStart), 1.0, 1000000.0));
        viewport()->update();
    } else {
        emit seek(frameAt(event->position().x(), gutter));
    }
}

void BoardTimeline::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_resizing.first >= 0) {
        auto const [shot, panel] = m_resizing;
        m_resizing = {-1, -1};
        emit durationChanged(shot, panel, m_resizeLength);
        viewport()->update();
    }
    if (event->button() == Qt::LeftButton)
        updateResizeCursor(event->buttons() == Qt::NoButton ? event->position() : QPointF(-1, -1));
}

void BoardTimeline::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
        // A modified shortcut not handled by Qt (for example, a disabled panel command) is not a frame step.
        if ((event->modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier) {
            event->ignore();
            return;
        }
        emit seek(m_frame + (event->key() == Qt::Key_Left ? -1 : 1));
        return;
    }
    QAbstractScrollArea::keyPressEvent(event);
}
