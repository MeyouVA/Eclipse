#include "board/ui/BoardTimeline.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/model/BoardProject.h"

#include <QCursor>
#include <QDockWidget>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QToolButton>
#include <QToolTip>
#include <QWheelEvent>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

namespace {
constexpr int rulerHeight = 25;
constexpr int panelHeight = 44;
constexpr int audioHeight = 29;
constexpr int minimumGutter = 65;
constexpr int rulerInset = 6;
constexpr int resizePreviewPadding = 5;
constexpr int cameraKeyY = rulerHeight + panelHeight - 8;
constexpr int cameraKeyRadius = 4;

class ReviewGutterButton final : public QToolButton {
public:
    ReviewGutterButton(QWidget* parent, std::function<void()> context)
        : QToolButton(parent), m_context(std::move(context)) {}

protected:
    bool event(QEvent* event) override
    {
        auto const type = event->type();
        if (type == QEvent::Hide || type == QEvent::UngrabMouse || type == QEvent::EnabledChange)
            m_contextPressed = false;
        if (isEnabled() && !visibleRegion().isEmpty()) {
            if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease || type == QEvent::MouseButtonDblClick) {
                auto const* const mouse = static_cast<QMouseEvent const*>(event);
                if (mouse->button() == Qt::RightButton && mouse->modifiers() == Qt::NoModifier) {
                    bool const inside = rect().contains(mouse->position().toPoint());
                    if (type != QEvent::MouseButtonRelease)
                        m_contextPressed = inside;
                    else {
                        bool const requested = std::exchange(m_contextPressed, false) && inside;
                        if (requested)
                            m_context();
                    }
                    event->accept();
                    return true;
                }
            }
            if (type == QEvent::ContextMenu) {
                // The exact press/release and focused context keys already handle this request.
                event->accept();
                return true;
            }
            if (hasFocus() && (type == QEvent::ShortcutOverride || type == QEvent::KeyPress)) {
                auto const* const key = static_cast<QKeyEvent const*>(event);
                bool const contextKey = (key->key() == Qt::Key_Menu && key->modifiers() == Qt::NoModifier)
                    || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier);
                if (contextKey) {
                    event->accept();
                    if (type == QEvent::KeyPress && !key->isAutoRepeat())
                        m_context();
                    return true;
                }
            }
        }
        return QToolButton::event(event);
    }

private:
    std::function<void()> m_context;
    bool m_contextPressed = false;
};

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
    auto* const rail = horizontalScrollBar();
    rail->setObjectName(QStringLiteral("BoardTimelinePanRail"));
    rail->setAccessibleName(tr("Timeline horizontal scroll"));
    QString const help = tr("Browse the timeline without moving the playhead.");
    rail->setToolTip(help);
    rail->setAccessibleDescription(help);
    rail->installEventFilter(this);
    setTabOrder(this, rail);
    auto const updateRailFocus = [rail](bool exposed) {
        rail->setFocusPolicy(exposed && rail->minimum() < rail->maximum() ? Qt::TabFocus : Qt::NoFocus);
    };
    connect(rail, &QScrollBar::rangeChanged, this, [this, updateRailFocus] {
        updateRailFocus(!viewport()->visibleRegion().isEmpty());
    });
    // Qt can keep an inactive dock visible but parked outside its native tab group's viewport.
    if (auto* const dock = qobject_cast<QDockWidget*>(parent))
        connect(dock, &QDockWidget::visibilityChanged, this, updateRailFocus);
    updateRailFocus(!viewport()->visibleRegion().isEmpty());
    connect(rail, &QScrollBar::sliderPressed, this, &BoardTimeline::clearPixelWheel);
    connect(rail, &QScrollBar::valueChanged, this, [this] {
        m_pixelWheelRemainder = 0.0;
        hideTrackToolTip();
        updateResizeCursor(m_resizeHover);
        viewport()->update();
    });
}

void BoardTimeline::addSoundtrackSlipControl()
{
    auto* const dock = qobject_cast<QDockWidget*>(parentWidget());
    if (m_soundSlip || !dock)
        return;
    // A viewport child inherits the scroll area's click-to-focus path and
    // could submit an Inspector field before the Slip command sees it.
    m_soundSlip = new QToolButton(dock);
    m_soundSlip->setObjectName(QStringLiteral("BoardSoundSlipButton"));
    m_soundSlip->setAccessibleName(tr("Slip Soundtrack"));
    m_soundSlip->setToolTip(tr("Slip Soundtrack: align source audio without moving the clip or picture. Right-click, or focus it and use Menu or Shift+F10, for Export Soundtrack WAV."));
    m_soundSlip->setAccessibleDescription(m_soundSlip->toolTip());
    m_soundSlip->setAutoRaise(true);
    m_soundSlip->setStyleSheet(QStringLiteral("QToolButton { padding: 0px 3px; border: 1px solid transparent; }"
                                            "QToolButton:hover { background-color: palette(button); }"
                                            "QToolButton:focus { border-color: palette(highlight); }"));
    m_soundSlip->installEventFilter(this);
    setTabOrder(horizontalScrollBar(), m_soundSlip);
    connect(dock, &QDockWidget::visibilityChanged, this, &BoardTimeline::updateSoundtrackSlipControl);
    connect(m_soundSlip, &QToolButton::clicked, this, &BoardTimeline::soundtrackSlipRequested);
    updateSoundtrackSlipControl();
}

void BoardTimeline::updateSoundtrackSlipControl(bool exposed)
{
    if (!m_soundSlip)
        return;
    int const gutter = std::min(rulerGutter(), viewport()->width());
    bool const show = !m_sound.asset.isEmpty() && gutter >= 36;
    auto const metrics = m_soundSlip->fontMetrics();
    int const labelEnd = rulerInset + viewport()->fontMetrics().horizontalAdvance(tr("Sound")) + 3;
    QString const compact = tr("Slip");
    QString const full = tr("Slip Sound");
    int const compactWidth = std::max(26, metrics.horizontalAdvance(compact) + 9);
    m_soundLabelBesideSlip = labelEnd + compactWidth + 3 <= gutter;
    int const left = m_soundLabelBesideSlip ? labelEnd : rulerInset - 2;
    int const room = std::max(0, gutter - left - 3);
    QString const text = !m_soundLabelBesideSlip && metrics.horizontalAdvance(full) + 9 <= room ? full : compact;
    m_soundSlip->setText(text);
    QRect const target(left, rulerHeight + panelHeight + 3, std::min(room, metrics.horizontalAdvance(text) + 9), audioHeight - 6);
    QPoint const anchor = viewport()->mapTo(m_soundSlip->parentWidget(), target.topLeft());
    m_soundSlip->setGeometry(QRect(anchor, target.size()));
    // Keep a parked native tab out of the focus chain. The button only
    // covers its own painted-gutter space, never a frame or clip hit.
    bool const showing = show && exposed && viewport()->isVisible()
        && viewport()->rect().contains(target) && !viewport()->visibleRegion().isEmpty();
    m_soundSlip->setFocusPolicy(showing ? Qt::TabFocus : Qt::NoFocus);
    if (!showing && m_soundSlip->hasFocus())
        m_soundSlip->clearFocus();
    m_soundSlip->setVisible(showing);
    if (showing)
        m_soundSlip->raise();
}

void BoardTimeline::addPanelReviewControl()
{
    auto* const dock = qobject_cast<QDockWidget*>(parentWidget());
    if (m_panelReview || !dock)
        return;
    // It sits in the paint-only panel gutter, but as a dock child it does
    // not take the viewport's click-to-focus path and submit an Inspector edit.
    m_panelReview = new ReviewGutterButton(dock, [this] { emit illustratedReviewMenuRequested(m_panelReview); });
    m_panelReview->setObjectName(QStringLiteral("BoardPanelReviewButton"));
    m_panelReview->setAccessibleName(tr("Panel Review"));
    m_panelReview->setToolTip(tr("Panel Review: browse, filter and mark storyboard panels. Right-click, or focus it and use Menu or Shift+F10, to export a Review Sheet or a PNG picture range, or prepare an editable cut copy."));
    m_panelReview->setAccessibleDescription(m_panelReview->toolTip());
    m_panelReview->setAutoRaise(true);
    m_panelReview->setStyleSheet(QStringLiteral("QToolButton { padding: 0px 3px; border: 1px solid transparent; }"
                                              "QToolButton:hover { background-color: palette(button); }"
                                              "QToolButton:focus { border-color: palette(highlight); }"));
    m_panelReview->installEventFilter(this);
    setTabOrder(m_soundSlip ? static_cast<QWidget*>(m_soundSlip.data()) : horizontalScrollBar(), m_panelReview);
    connect(dock, &QDockWidget::visibilityChanged, this, &BoardTimeline::updatePanelReviewControl);
    connect(m_panelReview, &QToolButton::clicked, this, [this] { emit panelReviewRequested(m_panelReview); });
    updatePanelReviewControl();
}

void BoardTimeline::updatePanelReviewControl(bool exposed)
{
    if (!m_panelReview)
        return;
    int const left = rulerInset - 3;
    int const room = std::max(0, std::min(rulerGutter(), viewport()->width()) - left - 3);
    auto const metrics = m_panelReview->fontMetrics();
    QString const text = tr("Review");
    int const width = std::min(room, metrics.horizontalAdvance(text) + 9);
    // Leave the upper gutter for the Panels label and a plain Timeline focus click.
    QRect const target(left, rulerHeight + 20, width, panelHeight - 22);
    m_panelReview->setText(metrics.elidedText(text, Qt::ElideRight, std::max(0, width - 8)));
    m_panelReview->setGeometry(QRect(viewport()->mapTo(m_panelReview->parentWidget(), target.topLeft()), target.size()));
    bool const showing = m_length > 0 && room >= 34 && exposed && viewport()->isVisible()
        && viewport()->rect().contains(target) && !viewport()->visibleRegion().isEmpty();
    m_panelReview->setFocusPolicy(showing ? Qt::TabFocus : Qt::NoFocus);
    if (!showing && m_panelReview->hasFocus())
        m_panelReview->clearFocus();
    m_panelReview->setVisible(showing);
    if (showing)
        m_panelReview->raise();
    viewport()->update();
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
    clearPixelWheel();
    hideTrackToolTip();
    m_resizePreview = false;
    if (m_resizing.first >= 0) {
        m_resizing = {-1, -1};
        m_resizePressX.reset();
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
    updateSoundtrackSlipControl();
    updatePanelReviewControl();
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

bool BoardTimeline::canRevealSoundtrackStart() const
{
    return !m_sound.asset.isEmpty() && m_sound.start >= 0 && m_sound.start < m_length
        && m_sound.length > 0 && viewport()->width() > rulerGutter();
}

void BoardTimeline::revealSoundtrackStart()
{
    if (!canRevealSoundtrackStart())
        return;
    int const gutter = rulerGutter();
    double const start = xAt(m_sound.start, gutter);
    if (start < gutter || start >= viewport()->width())
        horizontalScrollBar()->setValue(m_sound.start);
}

bool BoardTimeline::canRevealSoundtrackEnd() const
{
    return canRevealSoundtrackStart() && soundClipEnd() > qint64(m_sound.start) + 1;
}

void BoardTimeline::revealSoundtrackEnd()
{
    if (!canRevealSoundtrackEnd())
        return;
    qint64 const end = soundClipEnd();
    int const gutter = rulerGutter();
    // Keep some clip and some following frames around the end, where the rail allows.
    if (xAt(end - 1, gutter) < gutter || xAt(end, gutter) > viewport()->width())
        horizontalScrollBar()->setValue(int(end - 1) - visibleFrames() / 2);
}

void BoardTimeline::zoom(int direction)
{
    clearPixelWheel();
    hideTrackToolTip();
    hideResizePreview();
    int const gutter = rulerGutter();
    double const priorX = xAt(m_frame, gutter);
    // Keep an explicitly panned visible region instead of jumping back to an offscreen playhead.
    bool const follow = !viewport()->isVisible() || viewport()->visibleRegion().isEmpty()
        || (priorX >= gutter && priorX < viewport()->width());
    m_scale = std::clamp(m_scale * (direction > 0 ? 1.5 : 1.0 / 1.5), 0.1, 30.0);
    updateScrollBar();
    setFrame(m_frame, follow);
    updateResizeCursor(m_resizeHover);
}

QString BoardTimeline::frameLabel(int frame) const { return tr("Frame %1").arg(BoardFrameNumbers::display(m_startFrame, frame)); }

void BoardTimeline::updateFrameDescription()
{
    QString label = m_length > 0 ? frameLabel(m_frame) : QString();
    if (m_resizePreview) {
        QString const duration = m_resizeLength == 1 ? tr("1 frame") : tr("%1 frames").arg(m_resizeLength);
        label = tr("%1. Resize preview: %2, ending at project frame %3.").arg(label, duration).arg(resizePreviewEnd());
    }
    if (accessibleDescription() != label)
        setAccessibleDescription(label);
}

qint64 BoardTimeline::resizePreviewEnd() const
{
    return BoardFrameNumbers::display(m_startFrame, qint64(m_resizeStart) + m_resizeLength - 1);
}

void BoardTimeline::hideResizePreview()
{
    if (!m_resizePreview)
        return;
    m_resizePreview = false;
    updateFrameDescription();
    viewport()->update();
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

int BoardTimeline::scrubFrameAt(QPointF pos, int gutter) const
{
    int const frame = frameAt(pos.x(), gutter);
    // The rounded leading pixel of the soundtrack can be left of its
    // fractional origin. Scrubbing that painted pixel should reach the cue.
    if (frame < m_sound.start && soundClipHitRect(gutter).contains(pos.toPoint()))
        return m_sound.start;
    return frame;
}

int BoardTimeline::visibleFrames() const { return std::max(1, int((viewport()->width() - rulerGutter()) / m_scale)); }

void BoardTimeline::updateScrollBar()
{
    horizontalScrollBar()->setPageStep(visibleFrames());
    horizontalScrollBar()->setRange(0, std::max(0, m_length - visibleFrames()));
}

void BoardTimeline::resizeEvent(QResizeEvent* event)
{
    hideTrackToolTip();
    hideResizePreview();
    int const oldWidth = event->oldSize().width();
    int const newWidth = event->size().width();
    int const gutter = rulerGutter();
    double const priorX = xAt(m_frame, gutter);
    // Only keep a visible playhead in view. A deliberate pan away should survive a resize.
    bool const keepVisible = m_length > 0 && m_resizing.first < 0 && newWidth < oldWidth && newWidth > gutter
        && priorX >= gutter && priorX < oldWidth && viewport()->isVisible() && !viewport()->visibleRegion().isEmpty();

    QAbstractScrollArea::resizeEvent(event);
    updateSoundtrackSlipControl();
    updatePanelReviewControl();
    updateScrollBar();
    if (keepVisible && xAt(m_frame, gutter) >= newWidth)
        revealCurrentFrame();
    updateResizeCursor(m_resizeHover);
}

qint64 BoardTimeline::soundClipEnd() const
{
    return std::min(qint64(m_length), qint64(m_sound.start) + m_sound.length);
}

std::optional<QRectF> BoardTimeline::soundClipRect(int gutter) const
{
    if (m_sound.asset.isEmpty())
        return std::nullopt;
    double const left = std::max(double(gutter), xAt(m_sound.start, gutter));
    qint64 const end = soundClipEnd();
    double const right = std::min(double(viewport()->width()), xAt(end, gutter));
    if (right <= left)
        return std::nullopt;
    return QRectF(left, rulerHeight + panelHeight + 3, right - left - 1, audioHeight - 6);
}

QRect BoardTimeline::soundClipHitRect(int gutter) const
{
    auto const clip = soundClipRect(gutter);
    if (!clip)
        return {};
    QRectF const fill = clip->normalized();
    // Round both fill edges, rather than the width, so a one-pixel stripe has exactly one hit pixel.
    return QRect(fill.topLeft().toPoint(), fill.bottomRight().toPoint() - QPoint(1, 1))
        .intersected(viewport()->rect().adjusted(gutter, 0, 0, 0));
}

QString BoardTimeline::soundClipToolTip() const
{
    qint64 const end = soundClipEnd();
    qint64 const displayedStart = BoardFrameNumbers::display(m_startFrame, m_sound.start);
    qint64 const visibleLength = end - m_sound.start;
    QStringList lines{
        m_sound.muted ? tr("Project soundtrack: %1 (muted)").arg(m_sound.name) : tr("Project soundtrack: %1").arg(m_sound.name),
        visibleLength == 1 ? tr("Project frame %1 (1 frame)").arg(displayedStart)
            : tr("Project frames %1\u2013%2 (%3 frames)").arg(displayedStart)
                .arg(BoardFrameNumbers::display(m_startFrame, end - 1)).arg(visibleLength)
    };
    if (visibleLength < m_sound.length)
        lines.append(tr("Soundtrack duration: %1 frames (extends beyond the project)").arg(m_sound.length));
    if (m_sound.sourceOffset > 0)
        lines.append(m_sound.sourceOffset == 1 ? tr("Source offset: 1 frame") : tr("Source offset: %1 frames").arg(m_sound.sourceOffset));
    lines.append(tr("Click or drag to scrub."));
    for (auto& line : lines)
        line = line.toHtmlEscaped();
    return QStringLiteral("<qt>%1</qt>").arg(lines.join(QStringLiteral("<br>")));
}

void BoardTimeline::hideTrackToolTip()
{
    if (!m_trackToolTip.isEmpty() && QToolTip::text() == m_trackToolTip)
        QToolTip::hideText();
    m_trackToolTip.clear();
}

void BoardTimeline::clearPixelWheel()
{
    m_pixelWheelRemainder = 0.0;
    m_pixelWheelGesture = false;
}

bool BoardTimeline::panPixelWheel(QWheelEvent* wheel)
{
    auto* const rail = horizontalScrollBar();
    auto const phase = wheel->phase();
    bool const phased = phase != Qt::NoScrollPhase;
    if (wheel->modifiers() != Qt::NoModifier || wheel->buttons() != Qt::NoButton || m_resizing.first >= 0
        || rail->minimum() == rail->maximum() || (!phased && !wheel->angleDelta().isNull())) {
        clearPixelWheel();
        return false;
    }

    if (!phased && m_pixelWheelGesture)
        clearPixelWheel();
    if (phase == Qt::ScrollBegin && !m_pixelWheelGesture) {
        m_pixelWheelGesture = true;
        m_pixelWheelRemainder = 0.0;
    }
    auto const pixels = wheel->pixelDelta();
    auto const angles = wheel->angleDelta();
    bool const horizontal = std::abs(double(pixels.x())) > std::abs(double(pixels.y()))
        && (angles.isNull() || std::abs(double(angles.x())) > std::abs(double(angles.y())));
    bool const pan = horizontal && (!phased || m_pixelWheelGesture);
    if (pan) {
        // The rail is in frames; carry fractions without fighting its real endpoints.
        double const distance = m_pixelWheelRemainder - double(pixels.x());
        double const advance = std::trunc(distance / m_scale);
        double const target = rail->value() + advance;
        int const next = int(std::clamp(target, double(rail->minimum()), double(rail->maximum())));
        rail->setValue(next);
        bool const atEnd = (next == rail->minimum() && distance < 0) || (next == rail->maximum() && distance > 0);
        m_pixelWheelRemainder = atEnd ? 0.0 : distance - advance * m_scale;
        wheel->accept();
    } else if (!pixels.isNull()) {
        m_pixelWheelRemainder = 0.0;
    }
    if (phase == Qt::ScrollEnd)
        clearPixelWheel();
    return pan;
}

bool BoardTimeline::event(QEvent* event)
{
    auto const type = event->type();
    if (type == QEvent::Hide || type == QEvent::ParentAboutToChange || type == QEvent::WindowDeactivate)
        hideResizePreview();
    return QAbstractScrollArea::event(event);
}

bool BoardTimeline::eventFilter(QObject* watched, QEvent* event)
{
    auto* const rail = horizontalScrollBar();
    auto const type = event->type();
    if (m_soundSlip && watched == m_soundSlip) {
        if (type == QEvent::Hide || type == QEvent::UngrabMouse)
            m_soundContextPressed = false;
        if (m_soundSlip->isEnabled() && !m_soundSlip->visibleRegion().isEmpty()) {
            if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease) {
                auto const* mouse = static_cast<QMouseEvent const*>(event);
                if (mouse->button() == Qt::RightButton && mouse->modifiers() == Qt::NoModifier) {
                    bool const inside = m_soundSlip->rect().contains(mouse->position().toPoint());
                    if (type == QEvent::MouseButtonPress)
                        m_soundContextPressed = inside;
                    else {
                        bool const requested = m_soundContextPressed && inside;
                        m_soundContextPressed = false;
                        if (requested) {
                            event->accept();
                            emit soundtrackWavMenuRequested(m_soundSlip);
                            return true;
                        }
                    }
                    event->accept();
                    return true;
                }
            }
            if (type == QEvent::ContextMenu) {
                // The exact right-button and focused context-key paths below already handle the popup.
                event->accept();
                return true;
            }
            if (m_soundSlip->hasFocus() && (type == QEvent::ShortcutOverride || type == QEvent::KeyPress)) {
                auto const* key = static_cast<QKeyEvent const*>(event);
                if ((key->key() == Qt::Key_Menu && key->modifiers() == Qt::NoModifier)
                    || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier)) {
                    event->accept();
                    if (type == QEvent::KeyPress && !key->isAutoRepeat())
                        emit soundtrackWavMenuRequested(m_soundSlip);
                    return true;
                }
            }
        }
    }
    auto* const gutterButton = watched == m_soundSlip ? m_soundSlip.data()
        : watched == m_panelReview ? m_panelReview.data() : nullptr;
    if (gutterButton && gutterButton->hasFocus() && gutterButton->isEnabled() && !gutterButton->visibleRegion().isEmpty()
        && type == QEvent::ShortcutOverride) {
        auto* const key = static_cast<QKeyEvent const*>(event);
        if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
            event->accept(); // The exact focused button, not a remapped Playback action, owns Space.
            return true;
        }
    }
    if (watched == rail && rail->hasFocus() && rail->isEnabled() && !rail->visibleRegion().isEmpty()
        && (type == QEvent::ShortcutOverride || type == QEvent::KeyPress)) {
        auto* const key = static_cast<QKeyEvent*>(event);
        if ((key->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
            int const code = key->key();
            bool const lateral = code == Qt::Key_Left || code == Qt::Key_Right;
            bool const scroll = lateral || code == Qt::Key_Up || code == Qt::Key_Down
                || code == Qt::Key_PageUp || code == Qt::Key_PageDown || code == Qt::Key_Home || code == Qt::Key_End;
            if (scroll && type == QEvent::ShortcutOverride) {
                // These keys scroll the focused rail rather than moving the project playhead.
                key->accept();
                return true;
            }
            if (lateral && type == QEvent::KeyPress) {
                // Qt's inverted controls are useful for wheel input, but invert the horizontal arrow keys too.
                bool const increasesToRight = (rail->layoutDirection() == Qt::LeftToRight) != rail->invertedAppearance();
                rail->triggerAction((code == Qt::Key_Right) == increasesToRight
                        ? QAbstractSlider::SliderSingleStepAdd : QAbstractSlider::SliderSingleStepSub);
                key->accept();
                return true;
            }
        }
    }
    return QAbstractScrollArea::eventFilter(watched, event);
}

bool BoardTimeline::viewportEvent(QEvent* event)
{
    auto const type = event->type();
    if (type == QEvent::UngrabMouse || type == QEvent::Hide || type == QEvent::Move
        || type == QEvent::StyleChange || type == QEvent::FontChange)
        hideResizePreview();
    if (type == QEvent::Show || type == QEvent::Hide || type == QEvent::Move || type == QEvent::FontChange || type == QEvent::StyleChange) {
        updateSoundtrackSlipControl(type != QEvent::Hide);
        updatePanelReviewControl(type != QEvent::Hide);
    }
    if (event->type() == QEvent::Wheel && panPixelWheel(static_cast<QWheelEvent*>(event)))
        return true;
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
                    m_trackToolTip = QStringLiteral("<qt>%1<br>%2</qt>")
                        .arg(m_panelLabels[span - m_spans.constData()].toHtmlEscaped(), frames.toHtmlEscaped());
                    QToolTip::showText(help->globalPos(), m_trackToolTip, viewport(), panel);
                    return true;
                }
            }
        }
        if (m_resizing.first < 0 && QGuiApplication::mouseButtons() == Qt::NoButton) {
            QRect const painted = soundClipHitRect(gutter);
            if (painted.contains(pos)) {
                m_trackToolTip = soundClipToolTip();
                QToolTip::showText(help->globalPos(), m_trackToolTip, viewport(), painted);
                return true;
            }
        }
        hideTrackToolTip();
    } else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide || event->type() == QEvent::Move
        || event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange) {
        clearPixelWheel();
        hideTrackToolTip();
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
    painter.drawText(rulerInset, rulerHeight + (m_panelReview && !m_panelReview->isHidden() ? 14 : 25), tr("Panels"));
    if (!m_soundSlip || m_soundSlip->isHidden() || m_soundLabelBesideSlip)
        painter.drawText(6, rulerHeight + panelHeight + 19, tr("Sound"));
    int const gutter = rulerGutter();
    painter.setClipRect(QRect(gutter, 0, std::max(0, area.width() - gutter), area.height()));
    int const first = horizontalScrollBar()->value();
    QString const lastNumber = QString::number(BoardFrameNumbers::display(m_startFrame, m_length - 1));
    auto const rulerFont = painter.fontMetrics();
    auto const [previewRect, previewLabel] = m_resizePreview
        ? resizePreviewBadge(rulerFont, area, gutter) : QPair<QRect, QString>{};
    int const tickSpacing = std::max(68, rulerFont.horizontalAdvance(lastNumber) + 10);
    int const step = std::max(1, int(std::ceil(tickSpacing / m_scale)));
    for (qint64 at = (first / step) * qint64(step); at < m_length && xAt(at, gutter) < area.width(); at += step) {
        double const x = xAt(at, gutter);
        painter.drawLine(QLineF(x, rulerHeight - 5, x, rulerHeight));
        QString const number = QString::number(BoardFrameNumbers::display(m_startFrame, at));
        QPointF const labelPosition(x + 3, 15);
        if (previewRect.isEmpty() || !QRectF(rulerFont.boundingRect(number)).translated(labelPosition).intersects(previewRect))
            painter.drawText(labelPosition, number);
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
    if (auto const clip = soundClipRect(gutter)) {
        painter.fillRect(*clip, m_sound.muted ? inactive : QColor(37, 117, 99));
        painter.setPen(m_sound.muted ? colors.text().color() : QColor(Qt::white));
        painter.drawText(clip->adjusted(5, 0, -3, 0), Qt::AlignVCenter,
            painter.fontMetrics().elidedText(m_sound.name, Qt::ElideRight, std::max(0, int(clip->width()) - 8)));
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(95, 192, 245));
    auto const firstKey = std::lower_bound(m_cameraKeys.cbegin(), m_cameraKeys.cend(), first);
    for (auto key = firstKey; key != m_cameraKeys.cend() && xAt(*key, gutter) < area.width(); ++key) {
        double const x = xAt(*key, gutter);
        painter.drawPolygon(QPolygonF(QList<QPointF>{{x, cameraKeyY - cameraKeyRadius},
            {x + cameraKeyRadius, cameraKeyY}, {x, cameraKeyY + cameraKeyRadius}, {x - cameraKeyRadius, cameraKeyY}}));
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
    if (!previewRect.isEmpty()) {
        painter.fillRect(previewRect, colors.highlight());
        painter.setPen(colors.highlightedText().color());
        painter.drawText(previewRect.adjusted(resizePreviewPadding, 0, -resizePreviewPadding, 0),
                         Qt::AlignVCenter | Qt::TextSingleLine, previewLabel);
    }
}

QPair<QRect, QString> BoardTimeline::resizePreviewBadge(QFontMetrics const& metrics, QRect const& area, int gutter) const
{
    // Keep the existing frame readout, playhead and tick marks outside the badge.
    QRect room(gutter + rulerInset, 1, area.width() - gutter - 2 * rulerInset, rulerHeight - 6);
    double const playhead = xAt(m_frame, gutter);
    if (playhead >= room.left() && playhead <= room.right()) {
        int const x = int(playhead);
        auto const before = room.adjusted(0, 0, x - room.right() - 3, 0);
        auto const after = room.adjusted(x - room.left() + 3, 0, 0, 0);
        room = before.width() > after.width() ? before : after;
    }
    if (room.isEmpty() || metrics.height() > room.height())
        return {};

    qint64 const end = resizePreviewEnd();
    for (auto const& label : {tr("Preview: %1f \u00b7 End %2").arg(m_resizeLength).arg(end),
            tr("%1f \u00b7 End %2").arg(m_resizeLength).arg(end), tr("Preview: %1f").arg(m_resizeLength)}) {
        int const width = metrics.horizontalAdvance(label) + 2 * resizePreviewPadding;
        if (width > room.width())
            continue;
        double const edge = xAt(qint64(m_resizeStart) + m_resizeLength, gutter);
        int const x = int(std::clamp(edge + resizePreviewPadding, double(room.left()), double(room.right() - width + 1)));
        return {QRect(x, room.top(), width, room.height()), label};
    }
    return {};
}

std::optional<int> BoardTimeline::cameraKeyAt(QPointF pos, int gutter) const
{
    double const reach = cameraKeyRadius - std::abs(pos.y() - cameraKeyY);
    int const width = viewport()->width();
    if (reach <= 0 || pos.x() < gutter || pos.x() >= width)
        return std::nullopt;

    // Test only diamonds that are actually painted in this viewport.
    int const first = std::max(horizontalScrollBar()->value(), frameAt(pos.x() - reach, gutter));
    auto key = std::lower_bound(m_cameraKeys.cbegin(), m_cameraKeys.cend(), first);
    double closest = reach;
    std::optional<int> frame;
    for (; key != m_cameraKeys.cend(); ++key) {
        double const x = xAt(*key, gutter);
        if (x >= width || x >= pos.x() + reach)
            break;
        double const distance = std::abs(pos.x() - x);
        if (frame && qFuzzyCompare(distance, closest))
            frame = frameAt(pos.x(), gutter); // Overlapping, equidistant keys: keep ordinary scrubbing.
        else if (distance < closest) {
            closest = distance;
            frame = *key;
        }
    }
    return frame;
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
    int const gutter = rulerGutter();
    bool const resize = m_resizing.first >= 0 || (viewport()->isEnabled() && QRectF(viewport()->rect()).contains(pos)
        && resizeEdgeAt(pos, gutter) && !cameraKeyAt(pos, gutter));
    bool const showing = viewport()->testAttribute(Qt::WA_SetCursor) && viewport()->cursor().shape() == Qt::SizeHorCursor;
    if (resize && !showing)
        viewport()->setCursor(Qt::SizeHorCursor);
    else if (!resize && showing)
        viewport()->unsetCursor();
}

void BoardTimeline::mousePressEvent(QMouseEvent* event)
{
    clearPixelWheel();
    int const gutter = rulerGutter();
    if (event->button() != Qt::LeftButton || m_length == 0 || event->position().x() < gutter)
        return;
    auto const pos = event->position();
    auto const key = cameraKeyAt(pos, gutter);
    if (!key) {
        if (auto const* span = resizeEdgeAt(pos, gutter)) {
            m_resizing = {span->shot, span->panel};
            m_resizeStart = span->start;
            m_resizeLength = span->length;
            m_resizePressX = pos.x();
            m_resizePreview = true;
        }
    }
    updateResizeCursor({-1, -1});
    emit seek(key ? *key : scrubFrameAt(pos, gutter));
    if (m_resizePreview) {
        updateFrameDescription();
        viewport()->update();
    }
}

void BoardTimeline::mouseMoveEvent(QMouseEvent* event)
{
    if (!(event->buttons() & Qt::LeftButton)) {
        hideResizePreview();
        updateResizeCursor(event->buttons() == Qt::NoButton ? event->position() : QPointF(-1, -1));
        return;
    }
    int const gutter = rulerGutter();
    if (m_resizing.first >= 0) {
        qreal const x = event->position().x();
        // The grip extends inside the panel. Vertical motion alone must not resize it.
        if (m_resizePressX && x == *m_resizePressX)
            return;
        m_resizePressX.reset();
        double const edge = horizontalScrollBar()->value() + (x - gutter) / m_scale;
        int const length = int(std::clamp(std::round(edge - m_resizeStart), 1.0, 1000000.0));
        if (length != m_resizeLength) {
            m_resizeLength = length;
            if (m_resizePreview)
                updateFrameDescription();
        }
        viewport()->update();
    } else {
        emit seek(scrubFrameAt(event->position(), gutter));
    }
}

void BoardTimeline::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_resizing.first >= 0) {
        auto const [shot, panel] = m_resizing;
        m_resizing = {-1, -1};
        m_resizePressX.reset();
        hideResizePreview();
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
