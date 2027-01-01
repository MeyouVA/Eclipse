// Eclipse - the pose a layer is shown in, stage by stage.
#include "model/scene/ScenePose.h"

#include <QVarLengthArray>

#include <algorithm>
#include <cmath>

namespace {

using ScenePose::Asked;
using ScenePose::Stage;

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

// The layers whose reactions are being worked out: one met again, round in a ring, is taken as it is without them.
struct Reacting {
    Scene const* scene;
    int layer, frame;
    bool operator==(Reacting const&) const = default;
};
thread_local QVarLengthArray<Reacting, 16> s_reacting;

Pose changeOf(Scene const& scene, Layer const& layer, int index, int frame, PoseOverride const* over)
{
    Pose total;
    Reacting const here{&scene, index, frame};
    if (layer.reactions.isEmpty() || s_reacting.size() >= 16 || s_reacting.contains(here))
        return total;
    s_reacting.push_back(here);
    int read = 0;       // (several values of one layer: its pose worked out once)
    Pose theirs;
    for (Reaction const& r : layer.reactions) {
        int const from = scene.layerIndex(r.source);
        if (from < 0 || from == index)
            continue;
        if (read != r.source) {
            theirs = ScenePose::at(scene, from, frame, over);
            read = r.source;
        }
        total = Reaction::together(total, r.changeAt(Driver::read(theirs, r.value)));
    }
    s_reacting.pop_back();
    return total;
}

// What other layers' values make it do, on top of all that.  (A dragged pose is as shown: it has that in it.)
void reactions(Asked const& asked, Pose& pose)
{
    if (!asked.dragged && !asked.layer.reactions.isEmpty())
        pose = Reaction::added(pose, changeOf(asked.scene, asked.layer, asked.index, asked.frame, asked.over));
}

// Each has the last word over those above it.
constexpr Stage kStages[] = {columns, followers, reactions, flatten};

Pose shownAt(Scene const& scene, int layer, int frame, PoseOverride const* over, bool reacting)
{
    Layer const& l = scene.layers[layer];
    Pose const* const other = over ? over->otherPose(layer, frame) : nullptr;
    bool const main = over && over->layer == layer && over->frame == frame && !over->hasMatrix;
    Pose pose = main ? over->pose : other ? *other : l.poseAt(l.loopedFrame(frame));
    Asked const asked{scene, l, layer, frame, over, main || other != nullptr};
    for (Stage const stage : kStages)
        if (reacting || stage != reactions)
            stage(asked, pose);
    return pose;
}

}

Pose ScenePose::at(Scene const& scene, int layer, int frame, PoseOverride const* over)
{
    return shownAt(scene, layer, frame, over, true);
}

Pose ScenePose::reactionChange(Scene const& scene, int layer, int frame, PoseOverride const* over)
{
    return changeOf(scene, scene.layers[layer], layer, frame, over);
}

Pose ScenePose::asShown(Scene const& scene, int layer, int frame, Pose const& own)
{
    return scene.layers[layer].reactions.isEmpty() ? own : Reaction::added(own, reactionChange(scene, layer, frame));
}

ScenePose::Edit ScenePose::ownEdit(Scene const& scene, int layer, int frame, Pose const& from, Pose const& to)
{
    if (scene.layers[layer].reactions.isEmpty())
        return {from, to};
    Pose const own = shownAt(scene, layer, frame, nullptr, false);
    return {own, Reaction::stepped(own, from, to)};
}

Pose ScenePose::ownFor(Scene const& scene, int layer, int frame, Pose const& shown)
{
    Pose const own = scene.layers[layer].poseAt(frame);
    return scene.layers[layer].reactions.isEmpty() ? shown : Reaction::stepped(own, asShown(scene, layer, frame, own), shown);
}

double ScenePose::ownValue(Scene const& scene, int layer, int frame, double Pose::* field, double shown)
{
    Pose const change = reactionChange(scene, layer, frame);
    if (!Reaction::multiplies(field))
        return shown - change.*field;
    double const own = std::abs(change.*field) > 1e-9 ? shown / change.*field : shown;
    return field == &Pose::opacity ? std::clamp(own, 0.0, 1.0) : own;
}

double ScenePose::ownValue(Scene const& scene, int layer, int frame, int value, double shown)
{
    Pose pose;
    Driver::write(pose, value, shown);
    Reaction::eachValue([&](char const*, double Pose::* field) { pose.*field = ownValue(scene, layer, frame, field, pose.*field); });
    return Driver::read(pose, value);
}
