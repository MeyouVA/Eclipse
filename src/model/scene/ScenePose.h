// Eclipse - the pose a layer is shown in: its keyframes, then everything else that has a say in it, in a fixed order.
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

}
