// Eclipse - Spline Offset: dragged anywhere, the current layer's whole motion path goes with the pen.
#include "canvas/tools/Tools.h"

#include "model/document/Commands.h"
#include "model/scene/ScenePose.h"

#include <QLineF>

bool SplineOffsetTool::press(Pen const& pen)
{
    Scene const& scene = document().scene();
    if (layer() < 0 || layer() >= scene.layers.size() || scene.layers[layer()].keys.isEmpty()) {
        tell(tr("Spline Offset moves the motion path of a layer that has keyframes."));
        return false;
    }
    m_from = m_now = pen.at;
    return true;
}

void SplineOffsetTool::move(Pen const& pen)
{
    m_now = pen.at;
}

void SplineOffsetTool::release()
{
    if (QLineF(m_from, m_now).length() >= 1.0)
        document().offsetPath(layer(), offset());
}

void SplineOffsetTool::preview(PoseOverride& over) const
{
    // The layer where its moved path has it on this frame.
    over.layer = layer();
    over.frame = frame();
    Scene const& scene = document().scene();
    over.pose = ScenePose::asShown(scene, layer(), frame(), scene.layers[layer()].poseAt(frame()));
    QPointF const by = offset();
    over.pose.x += by.x();
    over.pose.y += by.y();
}

QPointF SplineOffsetTool::offset() const
{
    // The pen's move, seen in the space of what the layer hangs from (on this frame).
    Scene const& scene = document().scene();
    int const parent = layer() >= 0 && layer() < scene.layers.size() ? scene.parentIndex(layer()) : -1;
    QTransform const toView = (parent >= 0 ? scene.worldTransform(parent, frame()) : QTransform()) * sceneToView();
    if (!toView.isInvertible())
        return QPointF();
    QTransform const back = toView.inverted();
    return back.map(m_now) - back.map(m_from);
}
