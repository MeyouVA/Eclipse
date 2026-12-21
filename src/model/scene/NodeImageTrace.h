// Eclipse - inspect the existing picture wiring without evaluating a frame.
#pragma once

#include "EclipseExport.h"
#include "model/scene/NodeGraph.h"

namespace NodeImageTrace {
enum class Status { ImageRoute, NoRoute, MatteOnly, Unsupported, Invalid, TooLarge };
enum class Link { Cable, IntoGroup, OutOfGroup, Bypass, Matte, Relay, Uninspected };

struct Port {
    int node, index;
    bool output;
    bool operator==(Port const&) const = default;
};

struct Step {
    Port from, to;
    Link link;
    bool operator==(Step const&) const = default;
};

struct Result {
    Status status = Status::Invalid;
    QVector<Step> steps; // one occurrence of each relevant link, from the Display backwards
    int wires = 0;
    int totalSteps = 0;
    bool moreUninspected = false;
};

inline constexpr qsizetype maxNodes = 4096;

// Source: a single ordinary drawing node. Destination: an actual top-level Display.
ECLIPSE_MODEL_API Result inspect(NodeGraph const& graph, int drawing, int display);
}
