// Eclipse - the Camera view painted: over the drawings - the frame's edge, grids, guides, each tool's aids, the selection, the marquee.
#include "canvas/Canvas.h"
#include "canvas/tools/ToolHandler.h"
#include "actions/theme/InterfaceColours.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numeric>

#include "model/document/Commands.h"
#include "model/geometry/Deform.h"

bool Canvas::paintViewAids(QPainter& painter, QRectF const& frameRect, QTransform const& view)
{
    Scene const& scene = m_document->scene();
    Q_UNUSED(view);
    painter.setTransform(cameraViewTransform());
    painter.setClipping(false);
    QPen border(m_frameEdge);
    border.setCosmetic(true);
    painter.setPen(border);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(frameRect);
    if (m_cameraMask) {
        // Everything but the frame, darkened.
        QPainterPath outside;
        outside.addRect(frameRect.adjusted(-1e6, -1e6, 1e6, 1e6));
        outside.addRect(frameRect);
        painter.fillPath(outside, QColor(20, 20, 20, 215));
    }
    if (m_grid && !m_gridUnder && !m_playing)
        paintGrid(painter, frameRect);
    // Guides: right across the view, over the drawings.
    if (m_showGuides && !m_playing && !scene.guides.isEmpty()) {
        painter.save();
        painter.setTransform(cameraViewTransform());
        painter.setRenderHint(QPainter::Antialiasing, false);      // a crisp line a pixel wide
        QPen guidePen(QColor(60, 200, 230));
        guidePen.setCosmetic(true);
        painter.setPen(guidePen);
        double const reach = 100000.0;
        // (While one is dragged: as they are being put.)
        for (Scene::Guide const& guide : m_drag == DragGuide ? m_guideEdit : scene.guides) {
            if (guide.kind != Scene::Guide::Line)
                continue;
            if (guide.vertical)
                painter.drawLine(QPointF(guide.at, -reach), QPointF(guide.at, reach));
            else
                painter.drawLine(QPointF(-reach, guide.at), QPointF(reach, guide.at));
        }
        painter.restore();
    }
    paintGuide(painter);
    if (m_proportionGrid && !m_playing) {
        // The frame in thirds each way (or as many parts as Preferences says), to compose the picture by.
        QPen thirds(QColor(111, 168, 232, 200));
        thirds.setCosmetic(true);
        painter.setPen(thirds);
        for (int i = 1; i < m_propAcross; ++i) {
            double const x = frameRect.left() + frameRect.width() * i / m_propAcross;
            painter.drawLine(QPointF(x, frameRect.top()), QPointF(x, frameRect.bottom()));
        }
        for (int i = 1; i < m_propDown; ++i) {
            double const y = frameRect.top() + frameRect.height() * i / m_propDown;
            painter.drawLine(QPointF(frameRect.left(), y), QPointF(frameRect.right(), y));
        }
    }
    if (m_safeArea && !m_playing) {
        // Inside these the picture and the titles are safe from being cut off by a screen.
        QPen action(QColor(40, 40, 40, 200));
        action.setCosmetic(true);
        QPen title(QColor(111, 168, 232, 220));
        title.setCosmetic(true);
        title.setStyle(Qt::DashLine);
        QPointF const c = frameRect.center();
        auto inner = [&](double part) {
            return QRectF(c.x() - frameRect.width() * part / 2, c.y() - frameRect.height() * part / 2, frameRect.width() * part, frameRect.height() * part);
        };
        painter.setPen(action);
        painter.drawRect(inner(1.0 - m_safeMargin));
        painter.drawLine(c - QPointF(frameRect.width() * 0.02, 0), c + QPointF(frameRect.width() * 0.02, 0));
        painter.drawLine(c - QPointF(0, frameRect.width() * 0.02), c + QPointF(0, frameRect.width() * 0.02));
        painter.setPen(title);
        painter.drawRect(inner(1.0 - 2.0 * m_safeMargin));
    }

    if (!m_playing)
        paintBoneLayers(painter);
        if (m_symbolPivots && !m_drawingView && !m_playing) {
            // Show > Symbol Pivot: a mark on the pivot of each layer that shows a symbol.
            painter.save();
            painter.resetTransform();
            painter.setRenderHint(QPainter::Antialiasing, true);
            for (int l = 0; l < scene.layers.size(); ++l) {
                if (!scene.layers[l].showsSymbol() || !scene.shows(l))
                    continue;
                QPointF const at = pivotInView(l);
                // (A diamond, to tell it from the pivot of the layer in hand.)
                QPolygonF const diamond({at + QPointF(0, -11), at + QPointF(11, 0), at + QPointF(0, 11), at + QPointF(-11, 0)});
                painter.setBrush(Qt::NoBrush);
                painter.setPen(QPen(QColor(20, 20, 20), 3.4));
                painter.drawPolygon(diamond);
                painter.setPen(QPen(QColor(210, 110, 235), 2.0));
                painter.drawPolygon(diamond);
            }
            painter.restore();
        }
        paintMorphHints(painter);
        paintScanInfo(painter);
    if (ToolHandler const* const own = m_playing ? nullptr : handler(); own && own->paint(painter))
        return true;
    if (m_tool == DrawingPivot && !m_playing && !m_drawingView) {
        paintDrawingPivot(painter);
        return true;
    }
    if (m_tool == Transform && !m_playing) {
        if (m_layer >= 0 && m_layer < scene.layers.size() && scene.layers[m_layer].kind == Layer::Quadmap)
            paintQuadAids(painter);
        else
            paintTransformAids(painter);
        if (m_showControl || m_tx.controlPointsOnSelected)
            paintMotionPath(painter);
        return true;
    }
    if ((m_showControl || m_tx.controlPointsOnSelected) && !m_playing && m_layer >= 0 && m_layer < scene.layers.size()) {
        // The pivot of the current layer, and its bones, whatever tool is in hand.
        Layer const& layer = scene.layers[m_layer];
        QTransform const toWidget = worldOf(m_layer, m_frame) * viewTransform();
        painter.resetTransform();
        painter.setRenderHint(QPainter::Antialiasing, true);
        QPointF const pivot = toWidget.map(scene.pivotOf(m_layer, m_frame));
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(20, 20, 20), 3));
        painter.drawEllipse(pivot, 6, 6);
        painter.setPen(QPen(QColor(255, 190, 70), 1.4));
        painter.drawEllipse(pivot, 6, 6);
        painter.drawLine(pivot - QPointF(9, 0), pivot + QPointF(9, 0));
        painter.drawLine(pivot - QPointF(0, 9), pivot + QPointF(0, 9));
        paintMotionPath(painter);
        if (m_allDeformers) {
            // Show All Deformers: those of the other layers shown too, fainter.
            painter.save();
            painter.setOpacity(0.45);
            for (int other = 0; other < scene.layers.size(); ++other) {
                Layer const& them = scene.layers[other];
                if (other == m_layer || !scene.shows(other) || (them.bonesAt(m_frame).size() < 2 && !them.hasWarp()))
                    continue;
                // (Drawn as if in the current layer: their places brought into its coordinates.)
                QTransform const mine = layerViewTransform();
                if (!mine.isInvertible())
                    break;
                QTransform const into = worldOf(other, m_frame) * viewTransform() * mine.inverted();
                if (them.bonesAt(m_frame).size() >= 2) {
                    QVector<QPointF> joints = Deform::posedJoints(them.bonesAt(m_frame), poseOf(other, m_frame).bend);
                    for (QPointF& at : joints)
                        at = into.map(at);
                    paintBones(painter, joints, -1);
                }
                if (them.hasWarp()) {
                    QVector<QPointF> warped = Deform::posedWarp(them.warp, poseOf(other, m_frame).warp);
                    for (int i = 0; i + 2 < warped.size(); i += 3) {
                        QPointF const at = warped[i];
                        warped[i] = into.map(at);
                        for (int h : {1, 2})
                            if (!warped[i + h].isNull())
                                warped[i + h] = into.map(at + warped[i + h]) - warped[i];
                    }
                    paintWarp(painter, warped, them.warpClosed, -1);
                }
            }
            painter.restore();
        }
        if (layer.bonesAt(m_frame).size() >= 2 && m_tool != Rigging && m_tool != IK)
            paintBones(painter, Deform::posedJoints(layer.bonesAt(m_frame), poseOf(m_layer, m_frame).bend), -1);
        if (layer.hasWarp() && m_tool != Rigging && m_tool != Transform)
            paintWarp(painter, showsRest(m_layer) ? layer.warp : Deform::posedWarp(layer.warp, poseOf(m_layer, m_frame).warp), layer.warpClosed, -1);
    }
    if (m_tool == EditGradient && !m_playing) {
        paintGradientAids(painter);
        return true;
    }
    if (m_tool == ContourEditor && !m_playing) {
        paintContourAids(painter);
        paintMarquee(painter);      // (the box dragged round points of the curve)
        return true;
    }
    if (m_tool == IK && !m_playing && m_layer >= 0 && m_layer < scene.layers.size()) {
        Layer const& layer = scene.layers[m_layer];
        if (layer.bonesAt(m_frame).size() >= 2)
            paintBones(painter, Deform::posedJoints(layer.bonesAt(m_frame), poseOf(m_layer, m_frame).bend), m_drag == DragIK ? m_bone : -1);
        painter.save();
        painter.resetTransform();
        painter.setRenderHint(QPainter::Antialiasing, true);
        // A part that turns only so far: its range shown round its pivot, from its least angle (one colour) to its greatest.
        if (layer.ikLimited && layer.kind != Layer::Camera) {
            int const parent = scene.parentIndex(m_layer);
            QTransform const above = parent >= 0 ? scene.worldTransform(parent, m_frame) * viewTransform() : viewTransform();
            QPointF const centre = (scene.worldTransform(m_layer, m_frame) * viewTransform()).map(scene.pivotOf(m_layer, m_frame));
            double const base = std::atan2(above.m12(), above.m11()) * 180.0 / 3.14159265358979323846;
            double const low = std::min(layer.ikMin, layer.ikMax), high = std::max(layer.ikMin, layer.ikMax);
            auto ray = [&](double degrees, QColor const& colour) {
                double const r = (base + degrees) * 3.14159265358979323846 / 180.0;
                painter.setPen(QPen(colour, 2.0));
                painter.drawLine(centre, centre + QPointF(std::cos(r), std::sin(r)) * 40.0);
            };
            QColor fill = m_ikColours[0];
            fill.setAlpha(50);
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            QRectF const box(centre - QPointF(40, 40), QSizeF(80, 80));
            painter.drawPie(box, int(-(base + low) * 16), int(-(high - low) * 16));
            ray(low, m_ikColours[1]);
            ray(high, m_ikColours[2]);
        }
        // The point being pulled.
        if (m_drag == DragBoneIK && m_ikGrabbed >= 0 && m_ikGrabbed < scene.layers.size()) {
            QPointF const at = (scene.worldTransform(m_ikGrabbed, m_frame) * viewTransform()).map(m_ikLocal);
            painter.setPen(QPen(QColor(20, 20, 20), 1));
            painter.setBrush(m_ikColours[0]);
            painter.drawEllipse(at, 5.0, 5.0);
        }
        painter.restore();
        return true;
    }
    if (m_tool == Rigging && !m_playing && m_layer >= 0 && m_layer < scene.layers.size()) {
        if (m_rigMode == RigWeights) {
            // The pull painted for the chosen bone: warm where it is added, cool where it is taken away; the bone itself picked out.
            Layer const& layer = scene.layers[m_layer];
            QTransform const toWidget = layerViewTransform();
            painter.save();
            painter.resetTransform();
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(Qt::NoPen);
            QVector<SkinDab> all = layer.skin;
            all += m_weightDabs;
            for (SkinDab const& d : std::as_const(all)) {
                if (d.bone != m_weightBone)
                    continue;
                QPointF const c = toWidget.map(d.at);
                double const r = QLineF(toWidget.map(d.at), toWidget.map(d.at + QPointF(d.radius, 0.0))).length();
                QRadialGradient glow(c, std::max(r, 1.0));
                QColor const tint = d.strength >= 0 ? QColor(255, 90, 40) : QColor(60, 140, 255);
                QColor inner = tint, outer = tint;
                inner.setAlphaF(float(std::min(1.0, std::abs(d.strength)) * 0.35));
                outer.setAlphaF(0.0f);
                glow.setColorAt(0.0, inner);
                glow.setColorAt(1.0, outer);
                painter.setBrush(glow);
                painter.drawEllipse(c, r, r);
            }
            painter.restore();
            QVector<QPointF> const joints = weightJoints();
            paintBones(painter, joints, m_weightBone + 1 < joints.size() ? m_weightBone + 1 : -1);
            return true;
        }
        if (m_rigMode == RigPoints) {
            PointDeformer const& d = scene.layers[m_layer].pointDeformer;
            QVector<QPointF> points = d.points;
            if (m_drag == DragHandleRest && m_handleIndex >= 0 && m_handleIndex < points.size())
                points[m_handleIndex] = m_dragNow;
            paintHandles(painter, d, points, m_drag == DragHandleRest ? m_handleIndex : -1);
            return true;
        }
        if (m_rigMode != RigBones) {
            paintWarp(painter, warpRestDragged(), scene.layers[m_layer].warpClosed, m_drag == DragWarpRest ? m_warpIndex : -1);
            return true;
        }
        // The bones' zones of influence that are not everywhere: outlined round them, dashed.
        {
            Layer const& layer = scene.layers[m_layer];
            QTransform const toWidget = layerViewTransform();
            painter.save();
            painter.resetTransform();
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setBrush(Qt::NoBrush);
            for (int b = 0; b + 1 < layer.bonesAt(m_frame).size(); ++b) {
                BoneInfluence const zone = layer.influenceOf(b);
                QPolygonF shape = zone.type == BoneInfluence::Elliptic ? Deform::zoneShape(layer.bonesAt(m_frame), b, zone)
                                  : zone.type == BoneInfluence::Shaped ? zone.shape : QPolygonF();
                if (shape.size() < 3)
                    continue;
                QPen pen(b == m_bone ? QColor(255, 200, 60) : QColor(120, 200, 255), 1.2, Qt::DashLine);
                painter.setPen(pen);
                painter.drawPolygon(toWidget.map(shape));
            }
            painter.restore();
        }
        // The chain at rest, with the joint being dragged where the pointer has it.
        QVector<QPointF> joints = scene.layers[m_layer].bonesAt(m_frame);
        if (m_drag == DragJoint && m_bone >= 0 && m_bone < joints.size())
            joints[m_bone] = m_dragNow;
        paintBones(painter, joints, m_drag == DragJoint ? m_bone : -1);
        return true;
    }
    return false;
}

void Canvas::paintMoveGrid(QPainter& painter)
{
    bool const inLayer = m_drag == DragMove || m_drag == DragScale || m_drag == DragPoint || m_drag == DragHandle || m_drag == DragShape
                         || m_drag == DragJoint || m_drag == DragWarpRest || m_drag == DragHandleRest;
    if (!inLayer || !m_snapDragging || m_playing)
        return;
    QTransform const layerView = layerViewTransform();
    if (!layerView.isInvertible())
        return;
    double const step = m_moveSnapStep;
    double const across = QLineF(layerView.map(QPointF(0, 0)), layerView.map(QPointF(step, 0))).length();
    double const down = QLineF(layerView.map(QPointF(0, 0)), layerView.map(QPointF(0, step))).length();
    if (std::min(across, down) < 6.0)
        return;     // too fine to see
    QRectF const seen = layerView.inverted().mapRect(QRectF(rect()));
    double const left = std::floor(seen.left() / step) * step, top = std::floor(seen.top() / step) * step;
    if ((seen.right() - left) / step > 600 || (seen.bottom() - top) / step > 600)
        return;
    painter.save();
    painter.resetTransform();
    QPen faint(QColor(64, 156, 255, 45), 1.0);
    QPen origin(QColor(64, 156, 255, 110), 1.0);
    for (double x = left; x <= seen.right(); x += step) {
        painter.setPen(std::abs(x) < step / 2.0 ? origin : faint);
        painter.drawLine(layerView.map(QPointF(x, seen.top())), layerView.map(QPointF(x, seen.bottom())));
    }
    for (double y = top; y <= seen.bottom(); y += step) {
        painter.setPen(std::abs(y) < step / 2.0 ? origin : faint);
        painter.drawLine(layerView.map(QPointF(seen.left(), y)), layerView.map(QPointF(seen.right(), y)));
    }
    painter.restore();
}

void Canvas::paintSelectionAids(QPainter& painter)
{
    Scene const& scene = m_document->scene();
    Q_UNUSED(scene);
    if (!selecting() || m_playing)
        return;
    // The selection lives in the coordinates of its layer.
    QTransform const layerView = layerViewTransform();
    painter.setTransform(layerView);
    QColor const accent(64, 156, 255);
    if (hasSelection()) {
        Drawing const shown = previewDrawing();
        // Highlight what is selected: a thin line along each stroke, the edge of each fill.
        QPen mark(accent);
        mark.setCosmetic(true);
        mark.setWidthF(1.5);
        painter.setPen(mark);
        painter.setBrush(Qt::NoBrush);
        for (int i : m_selStrokes) {
            if (m_bboxSelection)
                break;      // BBox Selection Style: the box says it all
            QPolygonF line;
            for (StrokePoint const& p : shown.strokes[i].path())
                line.push_back(p.pos);
            painter.drawPolyline(line);
        }
        for (int i : m_selFills) {
            if (m_bboxSelection)
                break;
            for (QPolygonF const& outline : shown.fills[i].outlines)
                painter.drawPolygon(outline);
        }

        // Bounding box and handles, drawn in widget space so they keep their size when zooming.
        QRectF const bounds = m_drag != DragNone ? m_dragTransform.mapRect(m_dragBounds) : selectionBounds();
        painter.resetTransform();
        if ((m_drag == DragMove || m_drag == DragScale) && !m_alignLines.isEmpty()) {
            // What it is in line with.
            painter.setPen(QPen(QColor(240, 90, 160), 1.0));
            for (QLineF const& line : std::as_const(m_alignLines))
                painter.drawLine(layerView.map(line.p1()), layerView.map(line.p2()));
        }
        QPen box(accent);
        box.setStyle(Qt::DashLine);
        painter.setPen(box);
        if (m_hideManipulator && m_tool == Select) {
            // Hide Manipulator Controls: no box and no handles.
        } else if (m_drag == DragRotate || (m_tool == Perspective && m_drag == DragScale)) {
            painter.drawPolygon(layerView.map(m_dragTransform.map(QPolygonF(m_dragBounds))));
        } else {
            painter.drawPolygon(layerView.map(QPolygonF(bounds)));
            painter.setPen(QPen(accent));
            painter.setBrush(Qt::white);
            for (Handle h : {TopLeft, TopRight, BottomRight, BottomLeft}) {
                QPointF const p = layerView.map(handlePos(h, bounds));
                painter.drawRect(QRectF(p.x() - 4, p.y() - 4, 8, 8));
            }
            QPointF const top = layerView.map(QPointF(bounds.center().x(), bounds.top()));
            QPointF const knob = layerView.map(handlePos(Rotate, bounds));
            painter.drawLine(top, knob);
            painter.drawEllipse(knob, 5, 5);
        }
    }
    paintMarquee(painter);
}

void Canvas::paintMarquee(QPainter& painter)
{
    // The box (or lasso) being dragged round what is to be picked.
    if (m_drag != DragMarquee && m_drag != DragPaint && m_drag != DragPointMarquee && m_drag != DragControlBox)
        return;
    QColor const accent(64, 156, 255);
    painter.save();
    painter.setTransform(layerViewTransform());
    QPen pen(accent);
    pen.setCosmetic(true);
    pen.setStyle(Qt::DashLine);
    painter.setPen(pen);
    painter.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 40));
    if (m_dragLasso && m_drag != DragPointMarquee)
        painter.drawPolygon(m_lassoPath);
    else
        painter.drawRect(QRectF(m_dragStart, m_dragNow).normalized());
    painter.restore();
}

void Canvas::onActionShowCurrentDeformers()
{
    m_allDeformers = false;
    if (QAction* const shown = window() ? window()->findChild<QAction*>(QStringLiteral("ShowAllDeformers")) : nullptr)
        shown->setChecked(false);
    update();
}
