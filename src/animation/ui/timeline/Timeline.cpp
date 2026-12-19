// Eclipse - the Timeline: its rows, where things are in it, and following the scene.
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/timeline/TimelineHeaderLayout.h"

#include <QEvent>
#include <QLabel>
#include <QLineEdit>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSlider>
#include <QStyle>

#include "audio/sound/Sound.h"
#include "model/document/Commands.h"

namespace {

class SelectionSpan final : public QLabel {
public:
    SelectionSpan(Timeline* timeline, QSlider* zoom) : QLabel(timeline), m_timeline(timeline), m_zoom(zoom)
    {
        setObjectName(QStringLiteral("TimelineSelectionSpan"));
        setTextFormat(Qt::PlainText);
        setAlignment(Qt::AlignCenter);
        setFocusPolicy(Qt::NoFocus);
        setAccessibleDescription(Timeline::tr("Counts the selected time span in frames, not layers, drawings or keys."));
        setContentsMargins(4, 0, 4, 0);
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Ignored);
        QFont numbers = font();
        numbers.setPixelSize(11);
        setFont(numbers);
        timeline->viewport()->installEventFilter(this);
    }

    QSize sizeHint() const override { return QSize(QLabel::sizeHint().width(), 0); }
    QSize minimumSizeHint() const override { return QSize(0, 0); }

    void refresh()
    {
        int const first = m_timeline->selectionFirstFrame();
        int const last = m_timeline->selectionLastFrame();
        QString shown, full;
        if (m_timeline->hasRange() && first < last) {
            QString const from = QString::number(first + 1), to = QString::number(last + 1);
            // Count frame columns in the time interval, not selected layers, artwork or keys.
            QString const count = QString::number(last - first + 1);
            auto* const rail = m_timeline->horizontalScrollBar();
            int const handle = rail->style()->pixelMetric(QStyle::PM_ScrollBarSliderMin, nullptr, rail);
            // Leave the thumb room to travel as well as leaving it room to be drawn.
            int const minimumRail = std::max(64, 2 * handle + 8);
            int const available = m_timeline->viewport()->width() - m_zoom->width()
                                - contentsMargins().left() - contentsMargins().right();
            QFontMetrics const metrics = fontMetrics();
            QString const wide = Timeline::tr("Selected %1\u2013%2 (%3 frames)").arg(from, to, count);
            if (metrics.horizontalAdvance(wide) <= available - std::max(120, minimumRail)) {
                shown = wide;
            } else {
                // Prefer shorter wording even when the long label could just squeeze in.
                for (QString const& format : {Timeline::tr("Cells %1\u2013%2 (%3f)"),
                                              Timeline::tr("Cells %1\u2013%2\u00b7%3f"),
                                              Timeline::tr("Sel. %1\u2013%2\u00b7%3f")}) {
                    QString const next = format.arg(from, to, count);
                    if (metrics.horizontalAdvance(next) <= available - minimumRail) {
                        shown = next;
                        break;
                    }
                }
            }
            if (!shown.isEmpty())
                full = Timeline::tr("Selected time span: frames %1 to %2 (%3 frames)").arg(from, to, count);
        }

        if (text() != shown)
            setText(shown);
        if (accessibleName() != full) {
            setAccessibleName(full);
            setToolTip(full);
        }
        if (isHidden() != shown.isEmpty())
            setVisible(!shown.isEmpty());
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == m_timeline->viewport() && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange
                                                  || event->type() == QEvent::StyleChange))
            refresh();
        return QLabel::eventFilter(watched, event);
    }

private:
    Timeline* const m_timeline;
    QSlider* const m_zoom;
};

} // namespace

Timeline::Timeline(Document* document, QWidget* parent) : QAbstractScrollArea(parent), m_document(document)
{
    setFocusPolicy(Qt::ClickFocus);
    viewport()->setAutoFillBackground(false);
    setAcceptDrops(true);       // templates, from the Library
    viewport()->setAcceptDrops(true);
    // Beside the scroll bar: how wide the frames are drawn.
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    m_zoom = new QSlider(Qt::Horizontal, this);
    m_zoom->setObjectName(QStringLiteral("TimelineZoom"));
    m_zoom->setRange(4, 30);
    m_zoom->setValue(m_cellWidth);
    m_zoom->setFixedWidth(90);
    m_zoom->setToolTip(tr("Zoom: how wide the frames are"));
    addScrollBarWidget(m_zoom, Qt::AlignLeft);
    connect(m_zoom, &QSlider::valueChanged, this, &Timeline::setCellWidthFromControls);
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, &Timeline::hideMarkerToolTip);
    connect(m_document, &Document::changed, this, &Timeline::onDocumentChanged);
    auto* const span = new SelectionSpan(this, m_zoom);
    span->hide();
    addScrollBarWidget(span, Qt::AlignRight);
    connect(this, &Timeline::selectionChanged, span, &SelectionSpan::refresh);
    // A shorter or filtered scene can invalidate the range in onDocumentChanged.
    connect(m_document, &Document::changed, span, &SelectionSpan::refresh);
    span->refresh();
    rebuildRows();
    updateScrollBars();
}

bool Timeline::controlled(int layer) const
{
    Scene const& scene = m_document->scene();
    if (layer < 0 || layer >= scene.layers.size())
        return false;
    int const id = scene.layers[layer].id;
    for (Scene::Controller const& c : scene.controllers)
        if (c.layers.contains(id))
            return true;
    if (!scene.layers[layer].drivers.isEmpty())
        return true;
    for (Layer const& other : scene.layers)
        for (Driver const& d : other.drivers)
            if (d.source == id)
                return true;
    return false;
}

void Timeline::rebuildRows()
{
    Scene const& scene = m_document->scene();
    m_rows.clear();
    m_params.clear();
    int const count = int(scene.layers.size());
    QVector<QVector<int>> children(count);
    QVector<int> tops;
    for (int l = count - 1; l >= 0; --l) {
        int const parent = scene.parentIndex(l);
        (parent >= 0 && parent < count ? children[parent] : tops).push_back(l);
    }
    QVector<int> order;
    QVector<bool> listed(count, false);
    auto visit = [&](auto&& self, int l, int guard) -> void {
        if (listed[l] || guard > 256)
            return;
        listed[l] = true;
        order.push_back(l);
        for (int child : std::as_const(children[l]))
            self(self, child, guard + 1);
    };
    for (int l : std::as_const(tops))
        visit(visit, l, 0);
    for (int l = count - 1; l >= 0; --l)
        visit(visit, l, 0);     // (anything a damaged file left attached in a loop)
    for (int l : std::as_const(order)) {
        if (scene.foldedAway(l))
            continue;
        // A view of some of the layers only (the current one is always among them).
        if (l != m_layer && ((m_viewMode == ShowTagged && !scene.layers[l].tagged) || (m_viewMode == ShowSelected && !m_shownIds.contains(scene.layers[l].id))
                             || (m_viewMode == ShowControlled && !controlled(l))
                             || (m_viewMode == ShowSameGroup && scene.parentIndex(l) != scene.parentIndex(m_layer) && !scene.isAncestor(l, m_layer))))
            continue;
        if (l != m_layer && m_hiddenKinds.contains(int(scene.layers[l].kind)))
            continue;       // a kind of layer that is not shown
        m_rows.push_back(l);
        m_params.push_back(-1);
        // The row of each pose controller this layer is the first of.
        for (int c = 0; c < scene.controllers.size(); ++c) {
            int first = -1;
            for (int id : scene.controllers[c].layers)
                if ((first = scene.layerIndex(id)) >= 0)
                    break;
            if (first == l) {
                m_rows.push_back(l);
                m_params.push_back(kControllerRows + c);
            }
        }
        if (!parametersShown(l))
            continue;
        for (int which = 0; which < ParameterCount; ++which) {
            if (!parameterFor(scene.layers[l].kind, Parameter(which)))
                continue;
            m_rows.push_back(l);
            m_params.push_back(which);
        }
        // And the amount of each of its effects.
        for (int e = 0; e < scene.layers[l].effects.size(); ++e) {
            m_rows.push_back(l);
            m_params.push_back(ParameterCount + e);
        }
        // And the angle of each bone of the chain the drawings bend along.
        for (int b = 0; b + 1 < scene.layers[l].bones.size(); ++b) {
            m_rows.push_back(l);
            m_params.push_back(kBoneRows + b);
        }
        // And how far each point of its deformer is moved, across and down.
        if (scene.layers[l].hasWarp())
            for (int p = 0; p < scene.layers[l].warpPoints(); ++p)
                for (int side = 0; side < 2; ++side) {
                    m_rows.push_back(l);
                    m_params.push_back(kWarpRows + 2 * p + side);
                }
    }
    m_rowTops.clear();
    int top = 0;
    for (int row = 0; row < m_rows.size(); ++row) {
        m_rowTops.push_back(top);
        top += m_params[row] < 0 && thumbnailsShown(m_rows[row]) ? kThumbRowHeight : kRowHeight;
    }
    m_rowTops.push_back(top);
}

bool Timeline::thumbnailsShown(int layer) const
{
    Scene const& scene = m_document->scene();
    return layer >= 0 && layer < scene.layers.size() && scene.layers[layer].thumbnails && scene.layers[layer].holdsDrawings();
}

void Timeline::centreOnSelection()
{
    int const row = rowOfLayer(m_layer);
    if (row < 0)
        return;
    int const middle = rowTop(row) + rowHeight(row) / 2;
    verticalScrollBar()->setValue(middle - (viewport()->height() - kRulerHeight) / 2);
}

void Timeline::setViewMode(ViewMode mode)
{
    m_shownIds.clear();
    if (mode == ShowSelected)
        for (int l : selectedLayers())
            m_shownIds.push_back(m_document->scene().layers[l].id);
    m_viewMode = mode;
    m_extentRow = m_extentFrame = -1;
    m_extraLayers.clear();
    rebuildRows();
    updateScrollBars();
    emit selectionChanged();
    viewport()->update();
}

void Timeline::setKindShown(int kind, bool shown)
{
    if (shown == kindShown(kind))
        return;
    if (shown)
        m_hiddenKinds.removeAll(kind);
    else
        m_hiddenKinds.push_back(kind);
    // A block is counted in rows: it does not outlast them.
    m_extentRow = m_extentFrame = -1;
    m_extraLayers.clear();
    rebuildRows();
    updateScrollBars();
    emit selectionChanged();
    viewport()->update();
}

QVector<int> Timeline::rows() const
{
    QVector<int> layers;
    for (int row = 0; row < m_rows.size(); ++row)
        if (m_params[row] < 0)
            layers.push_back(m_rows[row]);
    return layers;
}

int Timeline::rowOfLayer(int layer) const
{
    return int(m_rows.indexOf(layer));
}

int Timeline::layerOfRow(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows[row] : -1;
}

int Timeline::rowAt(int y) const
{
    if (y < kRulerHeight)
        return -1;
    int const at = y - kRulerHeight + verticalScrollBar()->value();
    auto const after = std::upper_bound(m_rowTops.cbegin(), m_rowTops.cend(), at);
    int const row = int(after - m_rowTops.cbegin()) - 1;
    return row >= 0 && row < m_rows.size() ? row : -1;
}

int Timeline::headerWidthForViewport(int viewportWidth)
{
    return timeline_header_layout::Layout{viewportWidth, kSwitchWidth, kSwitches}.headerWidth(kWideHeaderWidth);
}

int Timeline::headerWidth() const
{
    return headerWidthForViewport(viewport()->width());
}

int Timeline::parameterWidth() const
{
    constexpr int minimumValueWidth = 44;
    return std::max(minimumValueWidth, kWideParamWidth - (kWideHeaderWidth - headerWidth()) / 2);
}

int Timeline::frameAt(int x) const
{
    return (x - headerWidth() + horizontalScrollBar()->value()) / m_cellWidth;
}

QRect Timeline::cellRect(int layer, int frame) const
{
    int const row = rowOfLayer(layer);
    if (row < 0)
        return QRect();
    return QRect(headerWidth() + frame * m_cellWidth - horizontalScrollBar()->value(),
                 kRulerHeight + rowTop(row) - verticalScrollBar()->value(), m_cellWidth, rowHeight(row));
}

QRect Timeline::switchRect(int layer, Switch which) const
{
    int const row = rowOfLayer(layer);
    if (row < 0)
        return QRect();
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    return layout.switchRect(int(which), kRulerHeight + rowTop(row) - verticalScrollBar()->value(), kRowHeight);
}

QRect Timeline::foldRect(int layer) const
{
    int const row = rowOfLayer(layer);
    Scene const& scene = m_document->scene();
    if (row < 0 || !scene.hasChildren(layer))
        return QRect();
    int const indent = indentOf(layer);
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    return QRect(layout.nameStart() + indent, kRulerHeight + rowTop(row) - verticalScrollBar()->value(), 12, kRowHeight);
}

QRect Timeline::nameRect(int layer) const
{
    int const row = rowOfLayer(layer);
    if (row < 0)
        return QRect();
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    int const start = layout.nameStart();
    return QRect(start, kRulerHeight + rowTop(row) - verticalScrollBar()->value(), parameterStart() - start, kRowHeight);
}

QRect Timeline::syncMarkRect(int layer) const
{
    Scene const& scene = m_document->scene();
    QRect const name = nameRect(layer);
    if (name.isNull() || layer < 0 || layer >= scene.layers.size() || (scene.layers[layer].syncGroup == 0 && scene.layers[layer].cloneGroup == 0))
        return QRect();
    int const inset = compactHeader() ? (scene.layers[layer].tagged ? 42 : 32) : 47;
    return QRect(name.right() - inset, name.top() + (kRowHeight - 8) / 2, 14, 8);
}

QRect Timeline::headerButtonRect(HeaderButton which) const
{
    constexpr int buttons = 56;
    // The buttons share the top row with, not over, the parameter column when names contract.
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    int const right = std::max(layout.nameStart() + buttons, std::min(viewport()->width(),
        std::max(parameterStart(), std::min(headerWidth(), 222))));
    return QRect(right - buttons + int(which) * 18, 3, 16, 16);
}

QRect Timeline::sceneEndRect() const
{
    if (!m_showSceneEnd)
        return QRect();
    int const x = headerWidth() + m_document->scene().frameCount() * m_cellWidth - horizontalScrollBar()->value();
    return QRect(x - 4, 0, 9, kRulerHeight);
}

QRect Timeline::markerRect(int marker) const
{
    Scene const& scene = m_document->scene();
    if (marker < 0 || marker >= scene.markers.size())
        return QRect();
    Scene::Marker const& m = scene.markers[marker];
    int const frame = marker == m_dragMarker ? m_markerFrame : m.frame;
    return QRect(headerWidth() + frame * m_cellWidth - horizontalScrollBar()->value(), 0, m.length * m_cellWidth, kMarkerBandHeight);
}

void Timeline::setCellWidth(int width)
{
    applyCellWidth(width, false);
}

void Timeline::applyCellWidth(int width, bool preserveViewedRegion, int pointerInGrid)
{
    width = std::clamp(width, 4, 30);
    if (width == m_cellWidth)
        return;
    m_pixelWheelGesture = false;
    hideMarkerToolTip();
    auto* const rail = horizontalScrollBar();
    int const first = rail->value();
    qint64 const before = qint64(m_frame) * m_cellWidth - first;
    qint64 const playhead = before + m_cellWidth / 2;
    int const room = viewport()->width() - headerWidth();
    // An offscreen playhead leaves either the viewed centre or the hit time under the pointer in place.
    bool const useViewAnchor = preserveViewedRegion && room > 0 && (playhead < 0 || playhead >= room)
        && viewport()->isVisible() && !viewport()->visibleRegion().isEmpty();
    qint64 scroll = qint64(m_frame) * width - before;
    if (useViewAnchor) {
        int const anchor = pointerInGrid >= 0 ? pointerInGrid : room / 2;
        qint64 const content = qint64(first) + anchor;
        qint64 scaled = qRound64(double(content) * width / m_cellWidth);
        if (pointerInGrid >= 0) {
            qint64 const cellStart = (content / m_cellWidth) * width;
            scaled = std::clamp(scaled, cellStart, cellStart + width - 1);
        }
        scroll = scaled - anchor;
    }
    m_cellWidth = width;
    updateScrollBars();
    rail->setValue(int(std::clamp(scroll, qint64(rail->minimum()), qint64(rail->maximum()))));
    if (m_zoom->value() != width) {
        QSignalBlocker const block(m_zoom);
        m_zoom->setValue(width);
    }
    viewport()->update();
}

void Timeline::setPlayRange(int start, int stop)
{
    if (start == m_playStart && stop == m_playStop)
        return;
    m_playStart = start;
    m_playStop = stop;
    viewport()->update();
}

void Timeline::setOnion(bool on, int previous, int next)
{
    m_onionOn = on;
    m_onionPrev = std::max(0, previous);
    m_onionNext = std::max(0, next);
    viewport()->update();
}

QRect Timeline::onionHandleRect(bool before) const
{
    int const sx = horizontalScrollBar()->value();
    if (before)
        return QRect(headerWidth() + (m_frame - m_onionPrev) * m_cellWidth - sx - 3, kRulerHeight - 8, 7, 8);
    return QRect(headerWidth() + (m_frame + m_onionNext + 1) * m_cellWidth - sx - 4, kRulerHeight - 8, 7, 8);
}

void Timeline::setShowWaveforms(bool on)
{
    m_waveforms = on;
    viewport()->update();
}

void Timeline::goToFrame(int frame)
{
    if (frame == m_frame)
        revealCurrentFrame();
    else
        setCurrentFrame(frame);
}

void Timeline::setCurrentCell(int layer, int frame)
{
    Scene const& scene = m_document->scene();
    layer = std::clamp(layer, 0, int(scene.layers.size()) - 1);
    frame = std::clamp(frame, 0, scene.frameCount() - 1);
    if (layer == m_layer && frame == m_frame)
        return;
    auto const kindFiltered = [this, &scene](int track) {
        return track >= 0 && track < scene.layers.size() && !kindShown(int(scene.layers[track].kind));
    };
    // The current layer is exempt from kind filters, just as it is from the view mode filter.
    bool const rowsChanged = layer != m_layer && (m_viewMode != ShowAll || kindFiltered(m_layer) || kindFiltered(layer));
    m_layer = layer;
    m_frame = frame;
    if (rowsChanged) {
        rebuildRows();
        updateScrollBars();
    }
    // A block is counted from the current cell: with another current cell it is gone.
    if (m_extentRow >= 0) {
        m_extentRow = m_extentFrame = -1;
        emit selectionChanged();
    }

    revealCurrentFrame();
    viewport()->update();
    emit currentCellChanged(m_layer, m_frame);
}

void Timeline::revealCurrentFrame()
{
    int const x = m_frame * m_cellWidth;
    int const visible = std::max(1, viewport()->width() - headerWidth());
    QScrollBar* const h = horizontalScrollBar();
    if (x < h->value())
        h->setValue(x);
    else if (x + m_cellWidth > h->value() + visible)
        h->setValue(x + m_cellWidth - visible);
}

void Timeline::onDocumentChanged()
{
    m_pixelWheelGesture = false;
    hideMarkerToolTip();
    closeEntry(false);
    m_thumbnails.clear();
    rebuildRows();
    updateScrollBars();
    Scene const& scene = m_document->scene();
    if (m_extentRow >= 0 && (m_extentRow >= m_rows.size() || m_extentFrame >= scene.frameCount() || rowOfLayer(m_layer) < 0))
        m_extentRow = m_extentFrame = -1;
    m_extraLayers.erase(std::remove_if(m_extraLayers.begin(), m_extraLayers.end(), [&](int l) { return l >= scene.layers.size(); }),
                        m_extraLayers.end());
    // The scene may have shrunk under the selection (undo, delete layer, shorter scene).
    int const layer = std::clamp(m_layer, 0, int(scene.layers.size()) - 1);
    int const frame = std::clamp(m_frame, 0, scene.frameCount() - 1);
    if (layer != m_layer || frame != m_frame) {
        m_layer = layer;
        m_frame = frame;
        emit currentCellChanged(m_layer, m_frame);
    }
    viewport()->update();
}

void Timeline::updateScrollBars()
{
    Scene const& scene = m_document->scene();
    // The ruler runs on a little after the scene ends, so that its end can be dragged out.
    int const contentWidth = (scene.frameCount() + kPastEnd) * m_cellWidth;
    int const contentHeight = rowTop(int(m_rows.size()));
    int const viewWidth = std::max(0, viewport()->width() - headerWidth());
    int const viewHeight = viewport()->height() - kRulerHeight;
    horizontalScrollBar()->setRange(0, std::max(0, contentWidth - viewWidth));
    horizontalScrollBar()->setPageStep(std::max(1, viewWidth));
    horizontalScrollBar()->setSingleStep(m_cellWidth);
    verticalScrollBar()->setRange(0, std::max(0, contentHeight - viewHeight));
    verticalScrollBar()->setPageStep(std::max(1, viewHeight));
    verticalScrollBar()->setSingleStep(kRowHeight);
}

void Timeline::resizeEvent(QResizeEvent* event)
{
    hideMarkerToolTip();
    int const oldWidth = event->oldSize().width();
    int const newWidth = event->size().width();
    int const oldRoom = oldWidth - headerWidthForViewport(oldWidth);
    int const newRoom = newWidth - headerWidthForViewport(newWidth);
    auto* const rail = horizontalScrollBar();
    // Match the ruler's centre line on the frame, not the changing width of its layer header.
    int const playhead = m_frame * m_cellWidth + m_cellWidth / 2;
    int const before = playhead - rail->value();
    bool const duringGesture = m_selecting || m_moving || m_scrubbing || m_dragEnd || m_dragOnion
        || m_dragMarker >= 0 || m_dragLayer >= 0 || m_dragParamLayer >= 0;
    bool const keepVisible = !duringGesture && newRoom > 0 && newRoom < oldRoom
        && before >= 0 && before < oldRoom && viewport()->isVisible() && !viewport()->visibleRegion().isEmpty();

    updateScrollBars();
    if (keepVisible && playhead - rail->value() >= newRoom) {
        if (newRoom >= m_cellWidth)
            revealCurrentFrame();
        else
            rail->setValue(playhead - newRoom + 1); // A zoomed column can be wider than the usable ruler.
    }
    if (m_entry)
        m_entry->setGeometry(parameterValueRect(m_entryLayer, m_entryParam));
}

void Timeline::setShowSceneEnd(bool on)
{
    if (m_showSceneEnd != on)
        hideMarkerToolTip();
    m_showSceneEnd = on;
    viewport()->update();
}

void Timeline::setRulerLocked(bool on)
{
    if (m_rulerLocked != on)
        hideMarkerToolTip();
    m_rulerLocked = on;
}

void Timeline::setReduceIndentation(bool on)
{
    m_reduceIndent = on;
    viewport()->update();
}

int Timeline::indentOf(int layer) const
{
    // Nested layers still show their hierarchy without spending the entire compact name on indent.
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    int const room = parameterStart() - layout.nameStart() - 28 - 22 - 24;
    int const step = std::min(m_reduceIndent ? 4 : 10, std::max(1, room / 6));
    return std::min(m_document->scene().depth(layer), 6) * step;
}
