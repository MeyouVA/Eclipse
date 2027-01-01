// Eclipse - the Camera view: the pen moved - what each drag does as it goes.
#include "canvas/Canvas.h"
#include "canvas/tools/ToolHandler.h"

#include <cmath>
#include <numeric>

#include "model/document/Commands.h"
#include "model/geometry/Deform.h"
#include "render/effects/Effects.h"

void Canvas::penMove(QPointF widgetPos, float pressure, Qt::KeyboardModifiers modifiers)
{
    if (m_drag == DragPoseTurn) {
        // Half a degree for each pixel across or down; Shift: in steps of 15 degrees.
        QPointF const by = (widgetPos - m_turnFrom) * 0.5;
        auto step = [modifiers](double a) { return modifiers & Qt::ShiftModifier ? std::round(a / 15.0) * 15.0 : a; };
        m_dragPose.rotY = step(m_poseStart.rotY + by.x());
        m_dragPose.rotX = std::clamp(step(m_poseStart.rotX - by.y()), -89.0, 89.0);
        update();
        return;
    }
    if (m_drag == DragLayerPick) {
        if (m_tx.lasso)
            m_layerPick << widgetPos;
        else
            m_layerPick = QPolygonF() << m_layerPick.first() << widgetPos;
        update();
        return;
    }
    if (m_drag == DragByTool) {
        if (ToolHandler* const own = handler())
            own->move({widgetPos, pressure, modifiers});
        update();
        return;
    }
    if (m_drag == DragControlPoint) {
        m_cpMoved = m_cpMoved || QLineF(m_cpDragPos, widgetPos).length() >= 1.0;
        m_cpDragPos = widgetPos;
        update();
        return;
    }
    if (m_drag == DragGuide && m_guideLine >= 0) {
        if (m_guideLine < m_guideEdit.size()) {
            QPointF const at = toFrame(widgetPos);
            m_guideEdit[m_guideLine].at = std::round(m_guideEdit[m_guideLine].vertical ? at.x() : at.y());
        }
        update();
        return;
    }
    if (m_drag == DragGuide) {
        if (m_activeGuide >= 0 && m_activeGuide < m_guideEdit.size() && m_guidePoint >= 0 && m_guidePoint < m_guideEdit[m_activeGuide].points.size())
            m_guideEdit[m_activeGuide].points[m_guidePoint] = toFrame(widgetPos);
        update();
        return;
    }
    // With a guide in use the brush and the pencil draw along it.
    if (m_drag == DragDraw && (m_tool == Brush || m_tool == Pencil))
        widgetPos = guided(widgetPos);
    else if (m_drag == DragShape && m_tool == Line)
        widgetPos = guidedFrom(layerViewTransform().map(m_dragStart), widgetPos);
    m_snapDragging = moveSnapNow(modifiers);
    QPointF const p = posing() || m_drag == DragPivot || m_drag == DragPan || m_drag == DragJoint || m_drag == DragWeights || m_drag == DragWarpRest || m_drag == DragHandleRest || m_drag == DragQuad || m_drag == DragRotateView ? QPointF() : toLayer(widgetPos);
    switch (m_drag) {
    case DragPoseMove: {
        // The offset is in the coordinates of the parent.
        if (m_maintaining) {
            // Away from the camera or towards it, and scaled to look as big as it did.
            Scene const& scene = m_document->scene();
            double const dy = viewTransform().map(m_dragStartScene).y() - widgetPos.y();
            double const by = -dy / std::max(m_zoom, 1e-6) * 2.0;
            double const depth = scene.depthOf(m_layer, m_frame);
            double const was = scene.depthScale(depth, m_frame), is = scene.depthScale(depth + by, m_frame);
            m_dragPose = m_poseStart;
            m_dragPose.z = m_poseStart.z + by;
            if (is > 1e-9) {
                m_dragPose.scaleX = m_poseStart.scaleX * was / is;
                m_dragPose.scaleY = m_poseStart.scaleY * was / is;
            }
            update();
            break;
        }
        if ((modifiers & Qt::AltModifier) && !m_noZDrag) {
            // With Alt: nearer or further instead - up the view is away from the camera.
            double const dy = viewTransform().map(m_dragStartScene).y() - widgetPos.y();
            m_dragPose = m_poseStart;
            m_dragPose.z = m_poseStart.z - dy / std::max(m_zoom, 1e-6) * 2.0;
            update();
            break;
        }
        QTransform const parent = parentSeen().inverted();
        QPointF d = parent.map(toScene(widgetPos)) - parent.map(m_dragStartScene);
        // With Shift the layer keeps level or upright: only the greater of across and down counts.
        if (modifiers & Qt::ShiftModifier)
            d = std::abs(d.x()) >= std::abs(d.y()) ? QPointF(d.x(), 0.0) : QPointF(0.0, d.y());
        m_dragPose = m_poseStart;
        m_dragPose.x += d.x();
        m_dragPose.y += d.y();
        {
            Scene const& scene = m_document->scene();
            int const camera = scene.cameraIndex();
            Pose const lens = camera >= 0 ? scene.layers[camera].poseAt(m_frame) : Pose();
            PoseOverride over;
            over.layer = m_layer;
            over.frame = m_frame;
            over.pose = m_poseStart;
            if (!(modifiers & Qt::ShiftModifier) && (scene.turned(m_layer, m_frame, &over) || lens.rotX != 0.0 || lens.rotY != 0.0)) {
                QTransform const start = scene.worldTransform(m_layer, m_frame, &over);
                if (start.isInvertible()) {
                    QPointF const held = start.inverted().map(m_dragStartScene), want = toScene(widgetPos);
                    auto seen = [&](double x, double y) {
                        PoseOverride trial = over;
                        trial.pose = m_dragPose;
                        trial.pose.x = x;
                        trial.pose.y = y;
                        return scene.worldTransform(m_layer, m_frame, &trial).map(held);
                    };
                    double x = m_dragPose.x, y = m_dragPose.y;
                    for (int step = 0; step < 6; ++step) {
                        QPointF const at = seen(x, y), miss = want - at;
                        if (std::hypot(miss.x(), miss.y()) < 0.01)
                            break;
                        double const h = 0.5;
                        QPointF const ax = (seen(x + h, y) - at) / h, ay = (seen(x, y + h) - at) / h;
                        double const det = ax.x() * ay.y() - ay.x() * ax.y();
                        if (std::abs(det) < 1e-9)
                            break;
                        x += (miss.x() * ay.y() - ay.x() * miss.y()) / det;
                        y += (ax.x() * miss.y() - miss.x() * ax.y()) / det;
                    }
                    m_dragPose.x = x;
                    m_dragPose.y = y;
                }
            }
        }
        if (moveSnapNow(modifiers)) {
            m_dragPose.x = onMoveGrid(m_dragPose.x);
            m_dragPose.y = onMoveGrid(m_dragPose.y);
        }
        update();
        break;
    }
    case DragPoseSkew: {
        // Pulled to the right the layer leans to the right: a degree for every few pixels.
        double const across = widgetPos.x() - viewTransform().map(m_dragStartScene).x();
        m_dragPose = m_poseStart;
        m_dragPose.skew = std::clamp(m_poseStart.skew + across * 0.25, -89.0, 89.0);
        update();
        break;
    }
    case DragPoseRotate: {
        QPointF const c = m_world0.map(m_dragPivot);
        QPointF const now = toScene(widgetPos);
        double const a0 = std::atan2(m_dragStartScene.y() - c.y(), m_dragStartScene.x() - c.x());
        double const a1 = std::atan2(now.y() - c.y(), now.x() - c.x());
        double degrees = (a1 - a0) * 180.0 / 3.14159265358979323846;
        // Take the short way round when the pointer crosses the half turn.
        degrees = std::remainder(degrees, 360.0);
        if (modifiers & Qt::ShiftModifier)
            degrees = std::round(degrees / 15.0) * 15.0;
        m_dragPose = m_poseStart;
        m_dragPose.rotation = m_document->scene().layers[m_layer].limitedAngle(onAngleStep(m_poseStart.rotation + degrees, modifiers));
        update();
        break;
    }
    case DragPoseScale: {
        // Measured in the layer as it was when the drag began, from the pivot.
        QPointF const pivot = m_dragPivot;
        QTransform const inv = m_world0.inverted();
        QPointF const from = (m_scaleFromPress ? inv.map(m_dragStartScene) : handlePos(m_dragHandle, m_dragBounds)) - pivot;
        QPointF const to = inv.map(toScene(widgetPos)) - pivot;
        double sx = std::abs(from.x()) > 1e-6 ? to.x() / from.x() : 1.0;
        double sy = std::abs(from.y()) > 1e-6 ? to.y() / from.y() : 1.0;
        // A side: that way only.
        if (m_dragHandle == TopSide || m_dragHandle == BottomSide)
            sx = 1.0;
        if (m_dragHandle == LeftSide || m_dragHandle == RightSide)
            sy = 1.0;
        bool const locked = !m_document->scene().layers[m_layer].separateScale;
        if (locked) {
            // Locked scale: in proportion, as far as the side or corner was pulled.
            double const s = m_dragHandle == TopSide || m_dragHandle == BottomSide ? sy : m_dragHandle == LeftSide || m_dragHandle == RightSide ? sx
                             : (std::abs(sx) >= std::abs(sy) ? sx : sy);
            sx = sy = s;
        } else if (modifiers & Qt::ShiftModifier) {
            double const s = std::max(std::abs(sx), std::abs(sy));
            sx = sx < 0 ? -s : s;
            sy = sy < 0 ? -s : s;
        }
        auto keep = [](double v) { return std::abs(v) < 0.01 ? (v < 0 ? -0.01 : 0.01) : v; };
        m_dragPose = m_poseStart;
        m_dragPose.scaleX = keep(m_poseStart.scaleX * sx);
        m_dragPose.scaleY = keep(m_poseStart.scaleY * sy);
        update();
        break;
    }
    case DragPivot:
        m_dragPivot = onMoveGrid(m_world0.inverted().map(toScene(widgetPos)), modifiers);
        update();
        break;
    case DragQuad: {
        Scene const& scene = m_document->scene();
        Layer const& layer = scene.layers[m_layer];
        QTransform const after = Layer::matrix(scene.poseOf(m_layer, m_frame), layer.pivot) * parentSeen();
        if (m_quadCorner >= 0 && m_quadCorner < m_dragQuad.size())
            m_dragQuad[m_quadCorner] = onMoveGrid(after.inverted().map(toScene(widgetPos)), modifiers);
        update();
        break;
    }
    case DragWeights: {
        // A dab each time the pointer has gone a quarter of the dab's size.
        QPointF const at = toLayer(widgetPos);
        if (!m_weightDabs.isEmpty() && QLineF(m_weightDabs.last().at, at).length() >= m_weightRadius / 4.0) {
            SkinDab next = m_weightDabs.last();
            next.at = at;
            m_weightDabs.push_back(next);
            update();
        }
        break;
    }
    case DragJoint:
    case DragWarpRest:
    case DragHandleRest:
        m_dragNow = onMoveGrid(toLayer(widgetPos), modifiers);
        update();
        break;
    case DragHandlePose: {
        Layer const& layer = m_document->scene().layers[m_layer];
        if (m_handleIndex < 0 || m_handleIndex >= layer.pointDeformer.points.size())
            break;
        if (m_dragPose.handles.size() < layer.pointDeformer.points.size())
            m_dragPose.handles.resize(layer.pointDeformer.points.size());
        m_dragPose.handles[m_handleIndex] = onMoveGrid(m_world0.inverted().map(toScene(widgetPos)), modifiers) - layer.pointDeformer.points[m_handleIndex];
        update();
        break;
    }
    case DragWarp: {
        // The point goes where the pointer is; a handle too, measured from its point as the pose has it.
        Layer const& layer = m_document->scene().layers[m_layer];
        if (m_warpIndex < 0 || m_warpIndex >= layer.warp.size())
            break;
        QPointF const target = onMoveGrid(m_world0.inverted().map(toScene(widgetPos)), modifiers);
        if (m_dragPose.warp.size() < layer.warp.size())
            m_dragPose.warp.resize(layer.warp.size());
        int const point = m_warpIndex / 3 * 3;
        if (m_warpIndex == point && m_controlSelect && m_warpPickedLayer == layer.id && m_warpPicked.size() > 1 && m_warpPicked.contains(point)) {
            // The points picked together go as far as the one in hand (their handles with them).
            QPointF const by = target - layer.warp[point] - m_dragPose.warp[point];
            for (int other : std::as_const(m_warpPicked))
                if (other >= 0 && other < layer.warp.size())
                    m_dragPose.warp[other] += by;
        } else if (m_warpIndex == point)
            m_dragPose.warp[point] = target - layer.warp[point];
        else
            m_dragPose.warp[m_warpIndex] = target - (layer.warp[point] + m_dragPose.warp[point]) - layer.warp[m_warpIndex];
        update();
        break;
    }
    case DragHint:
        m_hintNow = p;
        update();
        break;
    case DragBoneIK:
        boneIkMove(widgetPos);
        break;
    case DragIK:
        // From the angles it has now, so that the arm keeps bending the way it bends.
    {
        Layer const& chain = m_document->scene().layers[m_layer];
        QVector<double> stiffness;
        for (BoneInfluence const& z : chain.influences)
            stiffness.push_back(z.stiffness);
        m_dragPose.bend = Deform::solveIK(chain.bonesAt(m_frame), m_dragPose.bend, m_bone, m_world0.inverted().map(toScene(widgetPos)), stiffness);
    }
        update();
        break;
    case DragBone: {
        // Turn the bone so that it points at the pointer.
        Layer const& layer = m_document->scene().layers[m_layer];
        if (m_bone < 0 || m_bone + 1 >= layer.bonesAt(m_frame).size())
            break;
        QPointF const target = m_world0.inverted().map(toScene(widgetPos));
        if (m_dragPose.bend.size() <= m_bone)
            m_dragPose.bend.resize(m_bone + 1);
        QVector<QPointF> const posed = Deform::posedJoints(layer.bonesAt(m_frame), m_dragPose.bend);
        QPointF const from = posed[m_bone];
        QPointF const rest = layer.bonesAt(m_frame)[m_bone + 1] - layer.bonesAt(m_frame)[m_bone];
        double const degrees = 180.0 / 3.14159265358979323846;
        double parents = 0.0;  // how far the bones before it have turned it already
        for (int i = 0; i < m_bone; ++i)
            parents += m_dragPose.bend[i];
        double const wanted = std::atan2(target.y() - from.y(), target.x() - from.x()) * degrees - std::atan2(rest.y(), rest.x()) * degrees - parents;
        // The nearest way round from where it is, so that it never jumps a whole turn.
        double const now = m_dragPose.bend[m_bone];
        m_dragPose.bend[m_bone] = now + std::remainder(wanted - now, 360.0);
        update();
        break;
    }
    case DragPan:
        m_pan += widgetPos - m_lastWidgetPos;
        m_fitted = false;
        update();
        break;
    case DragZoom:
        zoomToolMove(widgetPos);
        break;
    case DragTrace:
        traceMove(widgetPos);
        break;
    case DragRotateView: {
        // By the angle the pointer has gone round the middle of the view.
        QPointF const middle(width() / 2.0, height() / 2.0);
        QLineF const before(middle, m_lastWidgetPos), now(middle, widgetPos);
        if (before.length() > 2.0 && now.length() > 2.0)
            rotateView(before.angleTo(now) > 180.0 ? 360.0 - before.angleTo(now) : -before.angleTo(now));
        break;
    }
    case DragShape:
        if (m_bending)
            bendLine(p);
        else
            updateShape(onMoveGrid(snapped(p), modifiers), modifiers);
        update();
        break;
    case DragCeBox:
    case DragSegment:
        m_dragNow = p;
        update();
        break;
    case DragPoint:
        m_dragNow = pointMagnet(onMoveGrid(snapped(p), modifiers));
        update();
        break;
    case DragPolyHandle:
        if (m_polyActive && !m_stroke.points.isEmpty()) {
            StrokePoint& point = m_stroke.points.last();
            QPointF const reach = p - point.pos;
            if (std::hypot(reach.x(), reach.y()) * m_zoom > 4.0) {
                if (!m_stroke.curve) {
                    for (StrokePoint& other : m_stroke.points)
                        other.corner = !other.handles;
                    m_stroke.curve = true;
                }
                point.handles = true;
                point.corner = false;
                point.out = reach;
                point.in = -reach;
            }
            m_polyHover = p;
            update();
        }
        break;
    case DragHandle:
        m_dragNow = onMoveGrid(p, modifiers);
        m_ceBreak = m_ceBreak || (modifiers & Qt::AltModifier);
        update();
        break;
    case DragDraw: {
        float const raw = pressure;
        if (m_tool == Pencil && m_pencilMinSize >= 100)
            pressure = 1.0f;
        // With Shift the line is a straight one, from where the pen went down to where it is.
        if ((modifiers & Qt::ShiftModifier) && (m_tool == Brush || m_tool == Pencil) && !m_stroke.points.isEmpty()) {
            m_stroke.points.resize(1);
            m_stroke.points.push_back({p, m_stroke.points.first().pressure});
            update();
            break;
        }
        // With the stabiliser the line follows the pen at a distance.
        QPointF at = p;
        if (m_stabiliser != StabiliserOff && (m_tool == Brush || m_tool == Pencil)) {
            // (A quick move goes in short steps, so that the line keeps as near to a fast pen as to a slow one.)
            QPointF const was = m_stabiliserPen;
            int const steps = std::clamp(int(std::ceil(QLineF(was, p).length() * m_zoom / 20.0)), 1, 200);
            for (int i = 1; i <= steps; ++i)
                m_stabiliserLine = stabilised(m_stabiliserLine, was + (p - was) * (double(i) / steps), m_stabiliserStrength);
            m_stabiliserPen = p;
            at = m_stabiliserLine;
        }
        // Skip samples that did not move: they add weight to the file and nothing to the line.
        QPointF const d = at - m_stroke.points.last().pos;
        if (std::hypot(d.x(), d.y()) * m_zoom >= 1.0) {
            StrokePoint point{at, pressure};
            if (m_tool == Pencil && m_pencilMinOpacity < 100)
                point.opacity = float((m_pencilMinOpacity + (100 - m_pencilMinOpacity) * std::clamp(raw, 0.0f, 1.0f)) / 100.0);
            m_stroke.points.push_back(point);
            m_rawPressure.push_back(raw);
            update();
        }
        break;
    }
    case DragErase: {
        if (m_eraserCuts || bitmapNow()) {
            if (m_stroke.points.isEmpty() || QLineF(m_stroke.points.last().pos, p).length() * m_zoom >= 1.0) {
                m_stroke.points.push_back({p, pressure});
                eraseStretch(std::max(0, int(m_stroke.points.size()) - 2));
                update();
            }
            break;
        }
        QPointF const from = toLayer(m_lastWidgetPos);
        double const radius = m_brushWidth / 2.0 * pressure;
        double const length = std::hypot(p.x() - from.x(), p.y() - from.y());
        int const steps = std::max(1, int(std::ceil(length / std::max(radius, 0.5))));
        for (int i = 1; i <= steps; ++i)
            eraseArtAt(from + (p - from) * (double(i) / steps), radius);
        break;
    }
    case DragPointMarquee:
        m_dragNow = p;
        update();
        break;
    case DragEnvelope:
        envelopeMove(p);
        break;
    case DragInk:
        inkAt(p);
        break;
    case DragRepaint:
        // Every few pixels: the whole way so far, cut from the drawing as it was (so the pieces do not pile up).
        if (QLineF(m_dragNow, p).length() * m_zoom >= 3.0) {
            m_dragNow = p;
            repaintTo(p, -1.0);
        }
        break;
    case DragRetouch:
        if (QLineF(m_dragNow, p).length() * m_zoom >= 3.0) {
            m_dragNow = p;
            retouchAt(p, m_retouchNow);
        }
        break;
    case DragSmooth:
        // Once for every few pixels the pen goes: the longer it is rubbed, the smoother.
        if (QLineF(m_dragNow, p).length() * m_zoom >= 3.0) {
            m_dragNow = p;
            smoothAt(p);
        }
        break;
    case DragThickness:
        if (m_opacityMode && m_thickStroke >= 0 && m_thickStroke < m_eraseArt.strokes.size()) {
            Stroke& line = m_eraseArt.strokes[m_thickStroke];
            if (m_thickKey >= 0 && m_thickKey < line.points.size()) {
                QPointF const screenFrom = layerViewTransform().map(m_thickPress), screenNow = layerViewTransform().map(p);
                m_thickMoved = m_thickMoved || QLineF(screenFrom, screenNow).length() > 2.0;
                // A hundred pixels up: fully solid; down: gone.
                line.points[m_thickKey].opacity = std::clamp(m_opacityStart + float((screenFrom.y() - screenNow.y()) / 100.0), 0.0f, 1.0f);
                update();
            }
            break;
        }
        if (m_thickStroke >= 0 && m_thickStroke < m_eraseArt.strokes.size()) {
            Stroke& line = m_eraseArt.strokes[m_thickStroke];
            if (m_thickKey >= 0 && m_thickKey < line.thickness.size() && line.width > 0.0f) {
                m_thickMoved = m_thickMoved || QLineF(m_thickPress, p).length() * m_zoom > 2.0;
                if (!m_thickMoved)
                    break;
                double const width = line.width;
                ThicknessPoint& key = line.thickness[m_thickKey];
                if (m_thickOneSide) {
                    // One side only: the edge on the pointer's side goes to the pointer; the other stays.
                    double const off = QPointF::dotProduct(p - m_thickPos0, m_thickAcross);
                    float const share = float(std::clamp(2.0 * std::abs(off) / width, 0.0, 24.0));
                    (off >= 0.0 ? key.left : key.right) = share;
                } else {
                    // How far the pointer is from the line there is how thick the line is to each side (as it leaned).
                    double const share = std::clamp(2.0 * QLineF(m_thickPos0, p).length() / width, 0.01, 24.0);
                    double const was = (key.left + key.right) / 2.0;
                    if (was > 1e-6) {
                        key.left = float(key.left * share / was);
                        key.right = float(key.right * share / was);
                    } else {
                        key.left = key.right = float(share);
                    }
                }
                update();
            }
        }
        break;
    case DragGradient: {
        if (!gradientValid())
            break;
        if (m_gradHandle == 1) {
            m_gradFrom = p;
            m_gradMoved = true;
        } else if (m_gradHandle == 2) {
            m_gradTo = p;
            m_gradMoved = true;
        } else if (m_gradMoved || QLineF(m_gradStartWidget, widgetPos).length() > 3.0) {
            // Drawn out afresh: from where the press was to where the pointer is.
            m_gradFrom = m_gradStart;
            m_gradTo = p;
            m_gradMoved = true;
        }
        if (m_gradMoved && m_gradStroke >= 0 && m_gradStroke < m_eraseArt.strokes.size()) {
            Stroke& line = m_eraseArt.strokes[m_gradStroke];
            line.gradPlaced = true;
            line.gradFrom = m_gradFrom;
            line.gradTo = m_gradTo;
        } else if (m_gradMoved && m_gradFill >= 0 && m_gradFill < m_eraseArt.fills.size()) {
            Fill& fill = m_eraseArt.fills[m_gradFill];
            fill.gradPlaced = true;
            fill.gradFrom = m_gradFrom;
            fill.gradTo = m_gradTo;
        }
        update();
        break;
    }
    case DragPaint:
    case DragControlBox:
    case DragMarquee:
        m_dragNow = p;
        if (m_dragLasso && (m_lassoPath.isEmpty() || QLineF(m_lassoPath.last(), p).length() * m_zoom >= 2.0))
            m_lassoPath.push_back(p);
        update();
        break;
    case DragMove: {
        // Select can still pick artwork during review. Ask the host only when that press starts a move.
        if (m_tool == Select && m_drawingPressGuard && p != m_dragStart && hasSelection() && !m_drawingPressGuard(Select)) {
            // Disarm this drag, not its selection or the button that still has to be released.
            m_drag = DragNone;
            m_dragTransform.reset();
            m_shapesPending = false;
            m_alignLines.clear();
            m_snapDragging = false;
            updateCursor();
            update();
            break;
        }
        if (m_shapesPending) {
            m_shapesPending = false;
            bringShapesAlong();
        }
        // With Shift it keeps level or upright: only the greater of across and down counts. Snapping (or Ctrl) puts it on the move grid.
        QPointF pulled = p - m_dragStart;
        if (modifiers & Qt::ShiftModifier)
            pulled = std::abs(pulled.x()) >= std::abs(pulled.y()) ? QPointF(pulled.x(), 0.0) : QPointF(0.0, pulled.y());
        QPointF const by = aligned(pulled, moveSnapNow(modifiers));
        m_dragTransform = QTransform::fromTranslate(by.x(), by.y());
        update();
        break;
    }
    case DragScale: {
        if (m_tool == Perspective) {
            // The corner in hand goes with the pointer; the other three stay: the box becomes any four-sided shape.
            QPolygonF const from({m_dragBounds.topLeft(), m_dragBounds.topRight(), m_dragBounds.bottomRight(), m_dragBounds.bottomLeft()});
            QPolygonF to = from;
            to[int(m_dragHandle) - int(TopLeft)] = p;
            QTransform pulled;
            if (QTransform::quadToQuad(from, to, pulled))
                m_dragTransform = pulled;
            update();
            break;
        }
        // Scale about the corner opposite the one being dragged.
        Handle const opposite = Handle((int(m_dragHandle) - TopLeft + 2) % 4 + TopLeft);
        QPointF const anchor = handlePos(opposite, m_dragBounds);
        QPointF const corner = handlePos(m_dragHandle, m_dragBounds);
        QPointF const to = alignedCorner(p, moveSnapNow(modifiers));        // Snap and Align (or Ctrl): onto the edges of the other artwork
        double sx = std::abs(corner.x() - anchor.x()) > 1e-6 ? (to.x() - anchor.x()) / (corner.x() - anchor.x()) : 1.0;
        double sy = std::abs(corner.y() - anchor.y()) > 1e-6 ? (to.y() - anchor.y()) / (corner.y() - anchor.y()) : 1.0;
        if (modifiers & Qt::ShiftModifier) {  // keep proportions
            double const s = std::max(std::abs(sx), std::abs(sy));
            sx = sx < 0 ? -s : s;
            sy = sy < 0 ? -s : s;
        }
        // Never collapse to nothing: that could not be undone by dragging back.
        if (std::abs(sx) < 0.01)
            sx = sx < 0 ? -0.01 : 0.01;
        if (std::abs(sy) < 0.01)
            sy = sy < 0 ? -0.01 : 0.01;
        m_dragTransform = QTransform::fromTranslate(-anchor.x(), -anchor.y()) * QTransform::fromScale(sx, sy)
            * QTransform::fromTranslate(anchor.x(), anchor.y());
        update();
        break;
    }
    case DragRotate: {
        QPointF const c = m_dragBounds.center();
        double const a0 = std::atan2(m_dragStart.y() - c.y(), m_dragStart.x() - c.x());
        double const a1 = std::atan2(p.y() - c.y(), p.x() - c.x());
        double degrees = (a1 - a0) * 180.0 / 3.14159265358979323846;
        if (modifiers & Qt::ShiftModifier)  // snap to 15 degrees
            degrees = std::round(degrees / 15.0) * 15.0;
        else
            degrees = onAngleStep(degrees, modifiers);
        m_dragTransform = QTransform::fromTranslate(-c.x(), -c.y()) * QTransform().rotate(degrees)
            * QTransform::fromTranslate(c.x(), c.y());
        update();
        break;
    }
    default:
        break;
    }
    m_lastWidgetPos = widgetPos;
}
