// Eclipse - the pose a layer is shown in, stage by stage.
#include "model/scene/ScenePose.h"

#include <algorithm>

namespace {

using ScenePose::Asked;

// A layer that is not to turn in space lies flat.
void flatten(Asked const& asked, Pose& pose)
{
    if (!asked.layer.enable3d) {
        pose.rotX = 0.0;
        pose.rotY = 0.0;
    }
}

// The values linked to function columns: as the columns have them (not while they are dragged).
void columns(Asked const& asked, Pose& pose)
{
    if (asked.dragged)
        return;
    for (ValueLink const& link : asked.layer.links)
        if (FunctionColumn const* const column = asked.scene.function(link.function)) {
            double const v = column->valueFor(link.value, asked.frame, asked.scene);
            Driver::write(pose, link.value, link.value == Driver::Opacity ? std::clamp(v, 0.0, 1.0) : v);
        }
}

// The values that follow other layers.  (Layers following one another in a ring go no deeper than a few rounds.)
void followers(Asked const& asked, Pose& pose)
{
    static thread_local int depth = 0;
    if (asked.layer.drivers.isEmpty() || depth >= 8)
        return;
    ++depth;
    for (Driver const& d : asked.layer.drivers) {
        int const from = asked.scene.layerIndex(d.source);
        if (from < 0 || from == asked.index)
            continue;
        Pose const theirs = ScenePose::at(asked.scene, from, asked.frame, asked.over);
        Driver::write(pose, d.value, Driver::read(theirs, d.sourceValue) * d.factor + d.offset);
    }
    --depth;
}

// Each has the last word over those above it.
constexpr ScenePose::Stage kStages[] = {flatten, columns, followers};

}

Pose ScenePose::at(Scene const& scene, int layer, int frame, PoseOverride const* over)
{
    Layer const& l = scene.layers[layer];
    Pose const* const other = over ? over->otherPose(layer, frame) : nullptr;
    bool const main = over && over->layer == layer && over->frame == frame && !over->hasMatrix;
    Pose pose = main ? over->pose : other ? *other : l.poseAt(l.loopedFrame(frame));
    Asked const asked{scene, l, layer, frame, over, main || other != nullptr};
    for (Stage const stage : kStages)
        stage(asked, pose);
    return pose;
}
