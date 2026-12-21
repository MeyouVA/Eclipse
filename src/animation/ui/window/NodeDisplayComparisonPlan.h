// Eclipse - bounded, in-memory plans for comparing two authored Display outputs.
#pragma once

#include "model/scene/NodeGraph.h"

#include <QSize>
#include <array>

class Scene;

namespace node_display_comparison {

inline constexpr int maxNodes = 48;
inline constexpr int maxCables = 128;

struct Plan {
    std::array<NodeGraph, 2> outputs;
    QSize size;
    QString issue;
};

Plan prepare(Scene const& scene, int frame, int a, int b);

}
