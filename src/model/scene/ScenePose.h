// Eclipse - the pose a layer is shown in: its keyframes, then everything else that has a say in it, in a fixed order.
// A pose being dragged is one as shown, whatever the layer reacts to.
// A picture is always made from this (or Scene::poseOf); Layer::poseAt is the keyframes alone, for editing them.
#pragma once

#include "model/scene/Scene.h"

namespace ScenePose {

// What is asked: the layer's pose on a frame, perhaps with poses being dragged in place of some keyframes.
struct Asked {
    Scene const& scene;
    Layer const& layer;
    int index;
    int frame;
    PoseOverride const* over;
    bool dragged;       // the pose started from is one being dragged, not the keyframes'
};

// A stage changes the pose the ones before it made; the list of them, in order, is in ScenePose.cpp.
using Stage = void (*)(Asked const&, Pose&);

Pose at(Scene const& scene, int layer, int frame, PoseOverride const* over = nullptr);

// While one of these stands, poses that take many frames to work out are kept: for drawing a frame.  The scene must not change meanwhile.
class Kept {
public:
    explicit Kept(Scene const& scene, PoseOverride const* over = nullptr);
    ~Kept();
    Kept(Kept const&) = delete;
    Kept& operator=(Kept const&) = delete;

private:
    void *m_mine = nullptr, *m_before = nullptr;
};

// What the layer's reactions add to its own pose on a frame (Reaction::added); nothing where there are none.
Pose reactionChange(Scene const& scene, int layer, int frame, PoseOverride const* over = nullptr);
// A pose of the layer's own, as it is shown once the layer reacts.
Pose asShown(Scene const& scene, int layer, int frame, Pose const& own);
// An edit of the pose as shown, made one of the layer's own: what its reactions add is never written into a keyframe.
struct Edit {
    Pose from, to;
};
Edit ownEdit(Scene const& scene, int layer, int frame, Pose const& from, Pose const& to);
// The layer's own pose for it to be shown as `shown` (one made from asShown of its keyframes' pose).
Pose ownFor(Scene const& scene, int layer, int frame, Pose const& shown);
// The same for one value: what to key for it to be shown as `shown`.
double ownValue(Scene const& scene, int layer, int frame, double Pose::* field, double shown);
double ownValue(Scene const& scene, int layer, int frame, int value, double shown);

}
