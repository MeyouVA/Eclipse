// Eclipse - the Timeline: the mouse - switches, picking, dragging cells and markers, dropping templates.
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/timeline/TimelineHeaderLayout.h"
#include "animation/ui/timeline/TimelinePlaybackRange.h"
#include "animation/ui/timeline/TimelineRulerBracket.h"

#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QRegion>
#include <QToolTip>
#include <QWheelEvent>

#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include <QMimeData>
#include <QScrollBar>

#include <algorithm>

namespace {

bool allLayersLocked(Scene const& scene)
{
    return std::all_of(scene.layers.cbegin(), scene.layers.cend(), [](Layer const& layer) { return layer.locked; });
}

}  // namespace


int Timeline::markerAtRulerPosition(QPoint pos) const
{
    if (pos.x() < headerWidth() || pos.y() < 0 || pos.y() >= kMarkerBandHeight)
        return -1;
    Scene const& scene = m_document->scene();
    for (int i = 0; i < scene.markers.size(); ++i)
        if (markerRect(i).contains(pos))
            return i;
    return -1;
}

void Timeline::hideMarkerToolTip()
{
    if (!m_markerToolTip.isEmpty() && QToolTip::text() == m_markerToolTip)
        QToolTip::hideText();
    m_markerToolTip.clear();
}

bool Timeline::panPixelWheel(QWheelEvent* wheel)
{
    auto const phase = wheel->phase();
    auto const angle = wheel->angleDelta();
    bool const phased = phase != Qt::NoScrollPhase;
    if (wheel->modifiers() != Qt::NoModifier || wheel->buttons() != Qt::NoButton || (!phased && !angle.isNull())) {
        m_pixelWheelGesture = false;
        return false;
    }
    if (phase == Qt::ScrollBegin)
        m_pixelWheelGesture = true;
    bool const ownsGesture = !phased || m_pixelWheelGesture;
    if (!phased || phase == Qt::ScrollEnd)
        m_pixelWheelGesture = false;

    auto const pixels = wheel->pixelDelta();
    auto const axis = angle.isNull() ? pixels : angle;
    // As in the scroll area, a diagonal uses one axis, with vertical winning a tie.
    bool const horizontal = qAbs(qint64(axis.x())) > qAbs(qint64(axis.y()));
    int const distance = horizontal ? pixels.x() : pixels.y();
    if (!distance)
        return false;
    auto* const rail = horizontal ? horizontalScrollBar() : verticalScrollBar();
    if (rail->minimum() == rail->maximum())
        return false;
    if (ownsGesture) {
        qint64 const target = qint64(rail->value()) - distance;
        rail->setValue(int(std::clamp(target, qint64(rail->minimum()), qint64(rail->maximum()))));
    }
    // A late pixel packet cannot pan via its angle after the local gesture ended.
    wheel->accept();
    return true;
}

bool Timeline::event(QEvent* event)
{
    if (m_moving && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)
        && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Control) {
        m_moveCopy = event->type() == QEvent::KeyPress;
        if (m_moveRows || m_moveFrames)
            viewport()->update();
    }
    return QAbstractScrollArea::event(event);
}

bool Timeline::viewportEvent(QEvent* event)
{
    auto const type = event->type();
    if (type == QEvent::Wheel && panPixelWheel(static_cast<QWheelEvent*>(event)))
        return true;
    if (type == QEvent::Leave || type == QEvent::Hide || type == QEvent::Move || type == QEvent::Resize
        || type == QEvent::MouseButtonPress)
        m_pixelWheelGesture = false;
    if (type != QEvent::ToolTip)
        return QAbstractScrollArea::viewportEvent(event);

    auto const* const help = static_cast<QHelpEvent const*>(event);
    QPoint const pos = help->pos();
    int const header = headerWidth();
    QRect const ruler(header, 0, viewport()->width() - header, kRulerHeight);
    if (ruler.contains(pos)) {
        Scene const& scene = m_document->scene();
        if (int const index = m_dragMarker < 0 ? markerAtRulerPosition(pos) : -1; index >= 0) {
            // Keep the tooltip only on the visible part this marker actually owns.
            QRegion target(markerRect(index).intersected(ruler));
            if (!m_rulerLocked)
                target -= sceneEndRect();
            if (m_onionOn) {
                target -= onionHandleRect(true).adjusted(-2, -2, 2, 2);
                target -= onionHandleRect(false).adjusted(-2, -2, 2, 2);
            }
            for (int i = 0; i < index; ++i)
                target -= markerRect(i);
            for (QRect const& part : target) {
                if (!part.contains(pos))
                    continue;
                Scene::Marker const& marker = scene.markers[index];
                QString const name = marker.name.isEmpty() ? tr("Unnamed Scene Marker") : marker.name;
                QString const span = marker.length == 1 ? tr("Frame %1").arg(marker.frame + 1)
                    : tr("Frames %1\u2013%2").arg(marker.frame + 1).arg(marker.frame + marker.length);
                m_markerToolTip = QStringLiteral("<qt><span style=\"white-space:pre-wrap\">%1</span><br>%2</qt>")
                    .arg(name.toHtmlEscaped(), span.toHtmlEscaped());
                QToolTip::showText(help->globalPos(), m_markerToolTip, viewport(), part);
                return true;
            }
        }
        int const origin = header - horizontalScrollBar()->value();
        if (auto const range = timeline_playback_range::brackets(m_playStart, m_playStop, scene.frameCount(), origin, m_cellWidth)) {
            int const slack = m_cellWidth < 8 ? 1 : 2;
            auto const target = [ruler, slack](QRect post) {
                post = post.intersected(ruler);
                return post.isEmpty() ? QRect() : post.adjusted(-slack, 0, slack, 0).intersected(ruler);
            };
            // At frame one the scene-start bracket already paints over the start post.
            QRect const start = range->start == 0 ? QRect() : target(range->startPost(kRulerHeight));
            QRect const stop = target(range->stopPost(kRulerHeight));
            if (start.contains(pos) || stop.contains(pos)) {
                // These posts are readouts. Don't offer their help over a draggable control.
                QRegion covered(sceneEndRect());
                if (m_onionOn) {
                    covered += onionHandleRect(true).adjusted(-2, -2, 2, 2);
                    covered += onionHandleRect(false).adjusted(-2, -2, 2, 2);
                }
                for (int i = 0; i < scene.markers.size(); ++i) {
                    QRect const marker = markerRect(i);
                    if (marker.intersects(start) || marker.intersects(stop))
                        covered += marker;
                }
                for (bool first : {true, false}) {
                    QRect const post = first ? start : stop;
                    if (!post.contains(pos))
                        continue;
                    QRegion const free = QRegion(post).subtracted(covered);
                    for (QRect const& part : free) {
                        if (!part.contains(pos))
                            continue;
                        QString const label = range->start == range->stop ? tr("Playback: frame %1").arg(range->start + 1)
                            : first ? tr("Playback Start: frame %1").arg(range->start + 1)
                                    : tr("Playback Stop: frame %1").arg(range->stop + 1);
                        QToolTip::showText(help->globalPos(), label, viewport(), part);
                        return true;
                    }
                }
            }
        }
        QToolTip::hideText();
        event->ignore();
        return true;
    }
    // These four switches affect the whole scene, not the layer below them.
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    if (pos.y() >= 0 && pos.y() < kRulerHeight) {
        int const column = layout.switchAt(pos.x());
        QString label;
        if (column == Enable)
            label = tr("Enable All Layers");
        else if (column == Solo)
            label = tr("Clear Solo Marks on All Layers");
        else if (column == Lock)
            label = allLayersLocked(m_document->scene()) ? tr("Unlock All Layers") : tr("Lock All Layers");
        else if (column == Onion)
            label = tr("Turn Off Onion Skin on All Layers");
        if (!label.isEmpty()) {
            QRect const target = layout.switchRect(column, 0, kRulerHeight);
            QToolTip::showText(help->globalPos(), label, viewport(), target);
            return true;
        }
    }

    if (!compactHeader())
        return QAbstractScrollArea::viewportEvent(event);

    QString label;
    if (pos.x() < header) {
        if (pos.y() < kRulerHeight) {
            if (headerButtonRect(AddLayer).contains(pos))
                label = tr("Add Layer");
            else if (headerButtonRect(DeleteLayer).contains(pos))
                label = tr("Delete Layer");
            else if (headerButtonRect(AddPeg).contains(pos))
                label = tr("Add Peg");
        } else if (int const row = rowAt(pos.y()); row >= 0) {
            int const layer = m_rows[row];
            Layer const& item = m_document->scene().layers[layer];
            if (isParamRow(row)) {
                Parameter const param = Parameter(m_params[row]);
                QString value = parameterText(layer, param);
                if (int const by = drivenBy(layer, param); by >= 0)
                    value += QStringLiteral("  \u2190 ") + m_document->scene().layers[by].name;
                label = tr("%1: %2").arg(rowName(layer, param), value);
            } else if (parameterToggleRect(layer).contains(pos)) {
                label = parametersShown(layer) ? tr("Hide Parameters") : tr("Show Parameters");
            } else if (pos.x() >= layout.nameStart()) {
                label = item.name;
                if (pos.x() >= parameterStart() && item.holdsDrawings()) {
                    int const drawing = item.drawingAt(m_frame);
                    if (drawing != Layer::kNoDrawing)
                        label = tr("%1: %2").arg(label, item.drawingLabel(drawing));
                }
            } else if (switchRect(layer, Enable).contains(pos)) {
                label = tr("Layer Visibility");
            } else if (switchRect(layer, Solo).contains(pos)) {
                label = tr("Solo Layer");
            } else if (switchRect(layer, Lock).contains(pos)) {
                label = tr("Lock Layer");
            } else if (switchRect(layer, Onion).contains(pos) && item.holdsDrawings()) {
                label = tr("Layer Onion Skin");
            } else if (switchRect(layer, Colour).contains(pos)) {
                label = tr("Layer Colour");
            }
        }
    }
    if (label.isEmpty())
        QToolTip::hideText();
    else
        QToolTip::showText(help->globalPos(), QStringLiteral("<qt>%1</qt>").arg(label.toHtmlEscaped()), viewport());
    return true;
}

bool Timeline::allowExplicitCellNavigation(int layer, int frame, QWidget* dialogParent) const
{
    if (!m_canNavigateExplicitly)
        return true;
    Scene const& scene = m_document->scene();
    layer = std::clamp(layer, 0, int(scene.layers.size()) - 1);
    frame = std::clamp(frame, 0, scene.frameCount() - 1);
    return (layer == m_layer && frame == m_frame) || m_canNavigateExplicitly(layer, frame, dialogParent);
}

void Timeline::setAllLayersLocked(bool locked, QWidget* dialogParent)
{
    if (!locked || !m_canLockLayers || m_canLockLayers(std::nullopt, dialogParent))
        m_document->setAllLocked(locked);
}

bool Timeline::pressSwitch(QPoint pos)
{
    Scene const& scene = m_document->scene();
    if (pos.x() >= headerWidth())
        return false;
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    int const column = pos.x() >= 0 && pos.x() < layout.switchInset ? Enable : layout.switchAt(pos.x());
    if (pos.y() < kRulerHeight) {
        // The row over the layers: every layer at once.
        if (column == Enable) {
            m_document->setAllVisible(true);
        } else if (column == Solo) {
            m_document->clearSolo();
        } else if (column == Lock) {
            setAllLayersLocked(!allLayersLocked(scene), window());
        } else if (column == Onion) {
            // Off for every layer.
            QVector<int> on;
            for (int l = 0; l < scene.layers.size(); ++l)
                if (scene.layers[l].onion)
                    on.push_back(l);
            m_document->editLayers(on, tr("Onion Skin Off"), [](Layer& l) { l.onion = false; });
        } else if (headerButtonRect(AddLayer).contains(pos)) {
            emit addLayerMenuRequested(viewport()->mapToGlobal(headerButtonRect(AddLayer).bottomLeft()));
        } else if (headerButtonRect(DeleteLayer).contains(pos)) {
            emit deleteLayerRequested();
        } else if (headerButtonRect(AddPeg).contains(pos)) {
            emit addPegRequested();
        }
        return true;
    }
    int const row = rowAt(pos.y());
    if (row < 0)
        return false;
    int const layer = m_rows[row];
    if (isParamRow(row)) {
        // The row of a parameter has no switches: a press on it picks the layer.
        closeEntry(true);
        clearRange();
        setCurrentCell(layer, m_frame);
        return true;
    }
    if (parameterToggleRect(layer).contains(pos)) {
        setParametersShown(layer, !parametersShown(layer));
        return true;
    }
    if (column == Enable) {
        m_document->setLayerVisible(layer, !scene.layers[layer].visible);
    } else if (column == Solo) {
        m_document->setLayerSolo(layer, !scene.layers[layer].solo);
    } else if (column == Lock) {
        bool const locked = scene.layers[layer].locked;
        if (locked || !m_canLockLayers || m_canLockLayers(layer, window()))
            m_document->setLayerLocked(layer, !locked);
    } else if (column == Onion) {
        if (scene.layers[layer].holdsDrawings())
            m_document->setLayerOnion(layer, !scene.layers[layer].onion);
    } else if (column == Colour) {
        emit trackColourRequested(layer);
    } else if (foldRect(layer).contains(pos)) {
        m_document->setLayerCollapsed(layer, !scene.layers[layer].collapsed);
    } else {
        return false;
    }
    return true;
}

void Timeline::pick(QPoint pos, bool press)
{
    int const row = rowAt(pos.y());
    int const layer = row >= 0 ? m_rows[row] : m_layer;
    if (pos.x() < headerWidth()) {
        if (press && row >= 0)
            setCurrentCell(layer, m_frame);
        return;
    }
    setCurrentCell(layer, frameAt(pos.x()));
}

Timeline::Drop Timeline::dropAt(QPoint pos, int& targetLayer) const
{
    Scene const& scene = m_document->scene();
    int const row = rowAt(pos.y());
    targetLayer = -1;
    if (pos.x() >= headerWidth() || row < 0)
        return DropNone;
    targetLayer = m_rows[row];
    if (targetLayer == m_dragLayer)
        return DropNone;
    int const within = pos.y() - kRulerHeight + verticalScrollBar()->value() - rowTop(row);
    if (within < rowHeight(row) / 4)
        return DropAbove;
    if (within >= rowHeight(row) - rowHeight(row) / 4)
        return DropBelow;
    // A layer cannot follow itself, directly or through others.
    return scene.isAncestor(m_dragLayer, targetLayer) ? DropNone : DropOnto;
}

void Timeline::mouseReleaseEvent(QMouseEvent*)
{
    if (m_exposureLayer >= 0) {
        endExposureDrag();
        return;
    }
    if (m_dragParamLayer >= 0) {
        m_dragParamLayer = -1;
        if (m_dragParamBegun)
            m_document->endMacro();     // however far it was dragged: one step
        m_dragParamBegun = false;
        return;
    }
    if (m_dragEnd) {
        m_dragEnd = false;
        viewport()->update();
        m_document->setFrameCount(m_endFrames);
        return;
    }
    if (m_dragOnion != 0) {
        m_dragOnion = 0;
        return;
    }
    if (m_dragMarker >= 0) {
        int const marker = m_dragMarker;
        m_dragMarker = -1;
        m_document->moveMarker(marker, m_markerFrame);     // over another marker: it goes back
        viewport()->update();
        return;
    }
    m_selecting = m_scrubbing = false;
    if (m_moving) {
        m_moving = false;
        if (m_moveRows || m_moveFrames) {
            Qt::KeyboardModifiers const keys = QGuiApplication::keyboardModifiers();
            moveSelection(m_moveRows, m_moveFrames, keys & Qt::ControlModifier, keys & Qt::AltModifier);
        } else {
            // Only a click in the block: that cell, and the block is gone.
            int const layer = m_rows[m_moveRow], frame = m_moveFrame;
            clearRange();
            setCurrentCell(layer, frame);
        }
        m_moveRows = m_moveFrames = 0;
        viewport()->update();
        return;
    }
    int const layer = m_dragLayer;
    Drop const drop = m_dragging ? m_drop : DropNone;
    int const target = m_dropLayer;
    m_dragLayer = -1;
    m_dragging = false;
    m_drop = DropNone;
    viewport()->update();
    if (drop == DropOnto) {
        m_document->setParent(layer, target);
    } else if (drop == DropAbove || drop == DropBelow) {
        dropLayer(layer, target, drop == DropBelow);
    }
}

void Timeline::dropLayer(int layer, int target, bool below)
{
    Scene const& scene = m_document->scene();
    if (layer < 0 || layer >= scene.layers.size() || target < 0 || target >= scene.layers.size() || layer == target)
        return;
    int parent = scene.parentIndex(target);
    int beside = target;
    bool behind = below;
    if (below && !scene.layers[target].collapsed) {
        bool any = false;
        int first = -1;
        for (int l = 0; l < scene.layers.size(); ++l)
            if (scene.parentIndex(l) == target) {
                any = true;
                if (l != layer && l > first)
                    first = l;
            }
        if (any) {
            parent = target;
            beside = first >= 0 ? first : layer;      // (the only one attached to it: it stays)
            behind = false;
        }
    }
    int const id = scene.layers[layer].id;
    m_document->beginMacro(tr("Move Layer"));
    bool placed = true;
    if (scene.parentIndex(layer) != parent)
        placed = m_document->setParent(layer, parent);     // (not into what hangs from it)
    if (placed && beside != layer)
        m_document->moveLayerBeside(scene.layerIndex(id), beside, behind);
    m_document->endMacro();
    setCurrentCell(scene.layerIndex(id), m_frame);
}

void Timeline::mousePressEvent(QMouseEvent* event)
{
    int const header = headerWidth();
    timeline_header_layout::Layout const layout{viewport()->width(), kSwitchWidth, kSwitches};
    QPoint const pos = event->pos();
    if (event->button() == Qt::LeftButton) {
        // Keep the ordinary onion-handle order and tolerance.
        int onionSide = 0;
        if (m_onionOn && pos.x() >= header - 4) {
            for (int side : {-1, 1}) {
                if (onionHandleRect(side < 0).adjusted(-2, -2, 2, 2).contains(pos)) {
                    onionSide = side;
                    break;
                }
            }
        }
        QRect const end = sceneEndRect();
        if (pos.x() >= header && !m_rulerLocked && end.contains(pos)) {
            // The generous trim hit must yield to visible onion ink, but not
            // where a bracket or playback post actually paints over the handle.
            bool visibleOnion = onionSide && (onionHandleRect(true).contains(pos) || onionHandleRect(false).contains(pos));
            if (visibleOnion) {
                int const origin = header - horizontalScrollBar()->value();
                auto const brackets = timeline_playback_range::brackets(m_playStart, m_playStop,
                    m_document->scene().frameCount(), origin, m_cellWidth);
                visibleOnion = !timeline_ruler_bracket::contains(pos, end.center().x(), kRulerHeight, true)
                    && !timeline_ruler_bracket::contains(pos, origin + 1, kRulerHeight, false)
                    && (!brackets || (!brackets->startPost(kRulerHeight).contains(pos) && !brackets->stopPost(kRulerHeight).contains(pos)));
            }
            if (!visibleOnion) {
                m_dragEnd = true;
                m_endFrames = m_document->scene().frameCount();
                return;
            }
        }
        if (onionSide) {
            m_dragOnion = onionSide;
            return;
        }
        // A scene marker taken by its band along the top of the ruler: it is dragged to other frames.
        if (int const i = markerAtRulerPosition(pos); i >= 0) {
            Scene::Marker const& marker = m_document->scene().markers[i];
            hideMarkerToolTip();
            m_dragMarker = i;
            m_markerFrame = marker.frame;
            m_markerGrab = (pos.x() - header + horizontalScrollBar()->value()) / m_cellWidth - marker.frame;
            return;
        }
        int const row = rowAt(pos.y());
        if (pos.y() >= kRulerHeight && isParamRow(row) && pos.x() >= parameterStart() && pos.x() < header) {
            // On a value: dragged left or right it goes down or up (a double-click types one).
            closeEntry(true);
            clearRange();
            if (m_rows[row] != m_layer)
                setCurrentCell(m_rows[row], m_frame);
            m_dragParamLayer = m_rows[row];
            m_dragParam = Parameter(m_params[row]);
            m_dragParamX = pos.x();
            m_dragParamFrom = parameter(m_dragParamLayer, m_dragParam);
            m_dragParamBegun = false;
            return;
        }
        if (pressSwitch(pos))
            return;
        bool inBlock = false;
        if (int const here = rowOfLayer(m_layer); m_extentRow >= 0 && here >= 0 && row >= 0 && pos.x() >= header) {
            int const f = frameAt(pos.x());
            inBlock = row >= std::min(here, m_extentRow) && row <= std::max(here, m_extentRow) && f >= selectionFirstFrame() && f <= selectionLastFrame();
        }
        if ((event->modifiers() & Qt::AltModifier) && !inBlock && beginExposureDrag(pos))
            return;
        bool const shift = event->modifiers() & Qt::ShiftModifier;
        if (pos.x() >= layout.nameStart() && pos.x() < header && row >= 0) {
            if (event->modifiers() & Qt::ControlModifier) {
                toggleLayer(m_rows[row]);
                return;
            }
            if (shift) {
                // Shift on a name: the layers from the current one to this one.
                extendSelection(m_rows[row], m_extentRow >= 0 ? m_extentFrame : m_frame);
                if (m_extentRow < 0 && m_rows[row] != m_layer) {
                    m_extentRow = row;
                    m_extentFrame = m_frame;
                    viewport()->update();
                    emit selectionChanged();
                }
                return;
            }
            m_dragLayer = m_rows[row];
            m_dragOrigin = pos;
        }
        if (pos.x() >= header && row >= 0) {
            if (shift) {
                extendSelection(m_rows[row], frameAt(pos.x()));
                return;
            }
            // Pressed in the block selected: it is taken hold of, to be dragged elsewhere.
            int const here = rowOfLayer(m_layer), frame = frameAt(pos.x());
            if (m_extentRow >= 0 && here >= 0 && row >= std::min(here, m_extentRow) && row <= std::max(here, m_extentRow)
                && frame >= selectionFirstFrame() && frame <= selectionLastFrame()) {
                m_moving = true;
                m_moveRow = row;
                m_moveFrame = frame;
                m_moveRows = m_moveFrames = 0;
                m_moveCopy = event->modifiers() & Qt::ControlModifier;
                return;
            }
            if (event->modifiers() == Qt::NoModifier && !allowExplicitCellNavigation(m_rows[row], frame, window()))
                return;
            m_selecting = true;   // dragging on selects a block
        } else if (pos.x() >= header) {
            m_scrubbing = true;   // on the ruler: dragging on goes through the frames
        }
        clearRange();
        pick(pos, true);
    } else if (event->button() == Qt::RightButton && pos.x() >= header && pos.y() < kRulerHeight) {
        setCurrentCell(m_layer, frameAt(pos.x()));     // the ruler: its menu is for the frame clicked
    } else if (event->button() == Qt::RightButton && pos.x() >= layout.nameStart()) {
        // The menu acts on the block when the pointer is in it; else on the cell under the pointer.
        int const row = rowAt(pos.y());
        int const frame = frameAt(pos.x());
        bool inBlock = false;
        if (m_extentRow >= 0 && row >= 0) {
            int const here = rowOfLayer(m_layer);
            inBlock = row >= std::min(here, m_extentRow) && row <= std::max(here, m_extentRow)
                      && (pos.x() < header || (frame >= selectionFirstFrame() && frame <= selectionLastFrame()));
        }
        if (!inBlock)
            pick(pos, true);
    }
}

// What a template dragged out of the Library is carried as (see LibraryView::kMimeType).
static char const kTemplateMime[] = "application/x-eclipse-template";
static char const kSymbolMime[] = "application/x-eclipse-symbol";

void Timeline::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat(QLatin1String(kTemplateMime)) || event->mimeData()->hasFormat(QLatin1String(kSymbolMime)))
        event->acceptProposedAction();
}

void Timeline::dragMoveEvent(QDragMoveEvent* event)
{
    if (event->mimeData()->hasFormat(QLatin1String(kTemplateMime)) || event->mimeData()->hasFormat(QLatin1String(kSymbolMime)))
        event->acceptProposedAction();
}

void Timeline::dropEvent(QDropEvent* event)
{
    bool const symbol = event->mimeData()->hasFormat(QLatin1String(kSymbolMime));
    if (!symbol && !event->mimeData()->hasFormat(QLatin1String(kTemplateMime)))
        return;
    // Over the cells: from the frame under the pointer.  Over the names: from the current frame.
    QPoint const pos = event->position().toPoint();
    int const frame = pos.x() >= headerWidth() ? std::clamp(frameAt(pos.x()), 0, m_document->scene().frameCount() - 1) : m_frame;
    event->acceptProposedAction();
    // (Over the cells it goes onto the layers of the same names, when the scene has them; over the names it comes as new layers.)
    QString const what = symbol ? QStringLiteral("symbol:") + QString::fromUtf8(event->mimeData()->data(QLatin1String(kSymbolMime)))
                                : QString::fromUtf8(event->mimeData()->data(QLatin1String(kTemplateMime)));
    emit templateDropped(what, frame, pos.x() >= headerWidth());
}

void Timeline::contextMenuEvent(QContextMenuEvent* event)
{
    if (event->pos().x() >= headerWidth() && event->pos().y() < kRulerHeight) {
        emit rulerMenuRequested(event->globalPos());
        return;
    }
    emit contextMenuRequested(event->globalPos());
}

void Timeline::deleteSelection()
{
    if (m_extentRow < 0)
        m_document->clearCell(m_layer, m_frame);
    else
        m_document->clearCells(selectedLayers(), selectionFirstFrame(), selectionLastFrame(), tr("Clear Cells"));
}

void Timeline::mouseMoveEvent(QMouseEvent* event)
{
    if (m_exposureLayer >= 0) {
        moveExposureDrag(frameAt(std::max(event->pos().x(), headerWidth())));
        return;
    }
    if (m_dragParamLayer >= 0) {
        int const moved = event->pos().x() - m_dragParamX;
        if (!m_dragParamBegun && std::abs(moved) < 3)
            return;     // not far enough to mean it
        if (m_dragParamLayer >= m_document->scene().layers.size())
            return;
        if (!m_dragParamBegun) {
            m_dragParamBegun = true;
            m_document->beginMacro(tr("Set %1").arg(rowName(m_dragParamLayer, m_dragParam)));
        }
        // A pixel is one of what places and angles are counted in, a hundredth of a scale or of the opacity.
        double step = m_dragParam == ScaleX || m_dragParam == ScaleY || m_dragParam == Opacity ? 0.01 : m_dragParam == Fov ? 0.5 : 1.0;
        if (isEffectRow(m_dragParam))
            step = rowInPercent(m_dragParamLayer, m_dragParam) ? 0.01 : 0.1;
        else if (isBoneRow(m_dragParam) || isWarpRow(m_dragParam))
            step = 1.0;
        else if (isControllerRow(m_dragParam))
            step = 0.02;
        setParameter(m_dragParamLayer, m_dragParam, m_dragParamFrom + moved * step);
        viewport()->update();
        return;
    }
    if (m_dragEnd) {
        int const x = event->pos().x() - headerWidth() + horizontalScrollBar()->value();
        m_endFrames = std::max(1, (x + m_cellWidth / 2) / m_cellWidth);
        viewport()->update();
        return;
    }
    if (m_dragOnion != 0) {
        int const at = int(std::floor(double(event->pos().x() - headerWidth() + horizontalScrollBar()->value()) / m_cellWidth));
        int previous = m_onionPrev, next = m_onionNext;
        if (m_dragOnion < 0)
            previous = std::clamp(m_frame - at, 0, 6);
        else
            next = std::clamp(at - m_frame, 0, 6);
        if (previous != m_onionPrev || next != m_onionNext) {
            m_onionPrev = previous;
            m_onionNext = next;
            viewport()->update();
            emit onionRangeChanged(previous, next);
        }
        return;
    }
    if (m_dragMarker >= 0) {
        Scene const& scene = m_document->scene();
        int const length = m_dragMarker < scene.markers.size() ? scene.markers[m_dragMarker].length : 1;
        int const frame = (event->pos().x() - headerWidth() + horizontalScrollBar()->value()) / m_cellWidth - m_markerGrab;
        m_markerFrame = std::clamp(frame, 0, std::max(0, scene.frameCount() - length));
        viewport()->update();
        return;
    }
    if (m_dragLayer >= 0 && (event->buttons() & Qt::LeftButton)) {
        if (!m_dragging && (event->pos() - m_dragOrigin).manhattanLength() >= 6)
            m_dragging = true;
        if (m_dragging) {
            m_drop = dropAt(event->pos(), m_dropLayer);
            viewport()->update();
        }
        return;
    }
    if (!(event->buttons() & Qt::LeftButton))
        return;
    if (m_moving) {
        int const y = std::clamp(event->pos().y(), int(kRulerHeight), kRulerHeight + rowTop(int(m_rows.size())) - verticalScrollBar()->value() - 1);
        int const row = rowAt(y);
        m_moveRows = row < 0 ? 0 : row - m_moveRow;
        m_moveFrames = frameAt(std::max(event->pos().x(), headerWidth())) - m_moveFrame;
        clampMove(m_moveRows, m_moveFrames);
        m_moveCopy = event->modifiers() & Qt::ControlModifier;
        viewport()->update();
        return;
    }
    if (m_scrubbing) {
        // Along the ruler: through the frames, like dragging the playhead.
        setCurrentCell(m_layer, frameAt(std::max(event->pos().x(), headerWidth())));
    } else if (m_selecting) {
        // Over the cells: a block from where the drag began to here.
        int const y = std::clamp(event->pos().y(), int(kRulerHeight), kRulerHeight + rowTop(int(m_rows.size())) - verticalScrollBar()->value() - 1);
        int const row = rowAt(y);
        if (row >= 0)
            extendSelection(m_rows[row], frameAt(std::max(event->pos().x(), headerWidth())));
    }
}

void Timeline::mouseDoubleClickEvent(QMouseEvent* event)
{
    int const row = rowAt(event->pos().y());
    if (isParamRow(row)) {
        if (event->pos().x() >= parameterStart() && event->pos().x() < headerWidth())
            editParameter(m_rows[row], Parameter(m_params[row]));
        return;
    }
    if (row >= 0 && nameRect(m_rows[row]).contains(event->pos()) && !foldRect(m_rows[row]).contains(event->pos()))
        emit renameLayerRequested(m_rows[row]);
}

void Timeline::wheelEvent(QWheelEvent* event)
{
    // Ctrl and the wheel: wider or narrower frames.
    if (event->modifiers() & Qt::ControlModifier) {
        int const delta = event->angleDelta().y();
        int const width = m_cellWidth + (delta > 0 ? 1 : -1);
        int pointerInGrid = -1;
        if (delta != 0 && event->modifiers() == Qt::ControlModifier && event->buttons() == Qt::NoButton) {
            QPoint const pos = viewport()->mapFromGlobal(event->globalPosition().toPoint());
            int const grid = pos.x() - headerWidth();
            if (grid >= 0 && viewport()->rect().contains(pos) && (pos.y() < kRulerHeight || rowAt(pos.y()) >= 0)
                && frameAt(pos.x()) < m_document->scene().frameCount())
                pointerInGrid = grid;
        }
        if (pointerInGrid >= 0)
            applyCellWidth(width, true, pointerInGrid);
        else
            setCellWidth(width);
        event->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(event);
}
