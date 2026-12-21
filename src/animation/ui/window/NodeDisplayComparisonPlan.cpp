// Eclipse - admit only closed, bounded 2D branches before calling the normal renderer.
#include "animation/ui/window/NodeDisplayComparisonPlan.h"

#include "model/scene/Scene.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace node_display_comparison {
namespace {

constexpr int maxLayers = 48;
constexpr int maxDepth = 16;
constexpr int maxPortCount = 16;
constexpr int maxExpandedVisits = 1024;
constexpr int maxSceneSide = 8192;
constexpr int maxPreviewSide = 2560;
constexpr int maxPreviewPixels = 2 * 1024 * 1024;
constexpr int maxRasterPixels = 24 * 1024 * 1024;
constexpr int maxSourceBytes = 48 * 1024 * 1024;
constexpr double coordinateLimit = 65536.0;

QString say(char const* text)
{
    return QCoreApplication::translate("NodeDisplayComparison", text);
}

bool between(double n, double low, double high)
{
    return std::isfinite(n) && n >= low && n <= high;
}

bool small(double n, double limit = coordinateLimit)
{
    return between(n, -limit, limit);
}

bool point(QPointF const& p)
{
    return small(p.x()) && small(p.y());
}

bool affine(QTransform const& t)
{
    return t.isAffine() && t.isInvertible()
        && small(t.m11(), 128.0) && small(t.m12(), 128.0) && small(t.m21(), 128.0) && small(t.m22(), 128.0)
        && small(t.dx()) && small(t.dy());
}

bool pose(Pose const& p)
{
    return point({p.x, p.y}) && small(p.scaleX, 64.0) && small(p.scaleY, 64.0) && small(p.rotation, 36000.0)
        && small(p.skew, 89.0) && small(p.z) && p.rotX == 0 && p.rotY == 0
        && between(p.fov, 0, 179) && between(p.opacity, 0, 1)
        && p.quad.isEmpty() && p.bend.isEmpty() && p.warp.isEmpty() && p.fx.isEmpty()
        && p.handles.isEmpty() && p.points.isEmpty();
}

struct Budget {
    qint64 work = 500000, raster = maxSourceBytes, exposures = 1000000, fadingSteps = 65536;
    int copies = 1;

    bool charge(qint64 amount)
    {
        if (amount < 0 || amount > work / copies)
            return false;
        work -= amount * copies;
        return true;
    }

    bool polygon(QPolygonF const& shape)
    {
        return charge(shape.size()) && std::all_of(shape.cbegin(), shape.cend(), point);
    }

    bool stroke(Stroke const& s)
    {
        if (s.points.size() > 2048 || s.thickness.size() > 64 || s.texture
            || !s.color.isValid() || !between(s.width, 0, 4096) || !between(s.unpaintedWidth, 0, 4096)
            || !point(s.gradFrom) || !point(s.gradTo))
            return false;
        int const factor = 1 + (s.curve ? 96 : 0) + (s.thickness.isEmpty() ? 0 : 64 + int(s.thickness.size()));
        qint64 const units = s.points.size() * qint64(factor);
        if (!charge(units))
            return false;
        // The canonical fading-stroke pass can subdivide each sampled segment again.
        if (s.fades()) {
            if (units > fadingSteps / 2000 / copies)
                return false;
            fadingSteps -= units * 2000 * copies;
        }
        for (auto const& p : s.points) {
            if (!point(p.pos) || !point(p.in) || !point(p.out) || !between(p.pressure, 0, 64)
                || !small(p.lean, 64) || !between(p.opacity, 0, 1))
                return false;
        }
        return std::all_of(s.thickness.cbegin(), s.thickness.cend(), [&](ThicknessPoint const& t) {
            return between(t.at, 0, double(s.points.size())) && between(t.left, 0, 64) && between(t.right, 0, 64);
        });
    }

    bool picture(Picture const& p)
    {
        auto const& i = p.image;
        auto const format = i.pixelFormat();
        if (p.linked || !p.file.isEmpty() || p.ownProfile || !p.colourSpace.isEmpty() || i.isNull() || i.depth() > 32
            || i.width() > maxSceneSide || i.height() > maxSceneSide
            || format.redSize() > 8 || format.greenSize() > 8 || format.blueSize() > 8 || format.alphaSize() > 8
            || format.typeInterpretation() == QPixelFormat::FloatingPoint || i.devicePixelRatioF() != 1.0
            || (i.colorSpace().isValid() && i.colorSpace() != QColorSpace(QColorSpace::SRgb))
            || !affine(p.placement) || p.size.isEmpty() || p.size.width() > 8192 || p.size.height() > 8192
            || (p.painted && (p.sheet < 0 || p.sheet >= Drawing::SheetCount)) || i.sizeInBytes() > raster)
            return false;
        raster -= i.sizeInBytes();
        if (!charge(p.clip.size()))
            return false;
        for (auto const& shape : p.clip)
            if (!polygon(shape))
                return false;
        return true;
    }

    bool keys(Layer const& layer, int frameCount)
    {
        if (layer.keys.size() > 2048 || !charge(layer.keys.size()))
            return false;
        int last = -1;
        for (auto const& k : layer.keys) {
            if (k.frame <= last || k.frame >= frameCount || !pose(k.pose)
                || !small(k.easeIn, 100) || !small(k.easeOut, 100)
                || !small(k.liftIn, 100) || !small(k.liftOut, 100)
                || !small(k.tension, 4) || !small(k.continuity, 4) || !small(k.bias, 4)
                || k.controls.size() > 16 || k.controlsZ.size() > 16 || k.curves.size() > Driver::ValueCount)
                return false;
            last = k.frame;
            if (!std::all_of(k.controls.cbegin(), k.controls.cend(), point)
                || !std::all_of(k.controlsZ.cbegin(), k.controlsZ.cend(), [](double v) { return small(v); }))
                return false;
            for (auto const& c : k.curves)
                if (c.value < 0 || c.value >= Driver::ValueCount || c.after < ValueCurve::Curved || c.after > ValueCurve::Held
                    || !point(c.in) || !point(c.out))
                    return false;
        }
        return true;
    }
};

QString artworkProblem(Scene const& scene, int frame, QHash<int, int> const& paintCopies)
{
    if (scene.width < 1 || scene.height < 1 || scene.width > maxSceneSide || scene.height > maxSceneSide)
        return say("Compare Displays supports scene dimensions up to 8192 × 8192.");
    if (frame < 0 || frame >= scene.frameCount() || scene.frameCount() > 100000)
        return say("Choose a frame in a supported scene of up to 100,000 frames.");
    if (scene.colourManaged || !scene.references.isEmpty() || scene.paletteLinks.size() > 1024
        || std::any_of(scene.paletteLinks.cbegin(), scene.paletteLinks.cend(), [](QString const& link) { return !link.isEmpty(); }))
        return say("Compare Displays does not follow linked palettes, reference media, or colour profiles.");
    if (!scene.writes.isEmpty() || !scene.controllers.isEmpty() || !scene.functions.isEmpty() || !scene.symbols.isEmpty())
        return say("Compare Displays does not run write outputs, controllers, function columns, or symbols.");
    if (!between(scene.fps, 0.01, 240.0) || !between(scene.fov, 0.1, 179.0) || !scene.background.isValid())
        return say("The scene has unsupported render settings.");
    if (scene.layers.size() > maxLayers || scene.palette.size() > 1024)
        return say("This scene has too many layers or swatches for a bounded comparison.");

    Budget budget;
    QSet<int> swatchIds;
    for (auto const& s : scene.palette) {
        if (s.id <= 0 || swatchIds.contains(s.id) || !s.color.isValid() || s.isTexture()
            || s.kind < Swatch::Solid || s.kind > Swatch::Radial || s.stops.size() > 64 || !budget.charge(s.stops.size()))
            return say("Compare Displays requires a bounded local colour palette without textures or ambiguous colours.");
        for (auto const& stop : s.stops)
            if (!between(stop.at, 0, 1) || !stop.color.isValid())
                return say("The scene contains an invalid gradient.");
        swatchIds.insert(s.id);
    }

    QSet<int> layerIds;
    for (auto const& l : scene.layers) {
        budget.copies = 1;
        if (l.id <= 0 || layerIds.contains(l.id))
            return say("The scene contains ambiguous layer identities.");
        layerIds.insert(l.id);
        if (!l.soundFile.isEmpty() || !l.soundClips.isEmpty() || !l.colourSpace.isEmpty())
            return say("Compare Displays does not follow sound, external media, or layer colour profiles.");
        if ((l.kind != Layer::DrawingLayer && l.kind != Layer::Peg && l.kind != Layer::Camera
             && l.kind != Layer::ColourCard && l.kind != Layer::Group && l.kind != Layer::Annotation && l.kind != Layer::Sound)
            || l.symbolId || l.parentBone != -1 || !l.bones.isEmpty() || !l.warp.isEmpty() || !l.quad.isEmpty()
            || l.constraint.kind != Constraint::None || l.pointDeformer.kind != PointDeformer::None
            || !l.drivers.isEmpty() || !l.links.isEmpty() || !l.morphs.isEmpty() || l.glue
            || l.cloneGroup || l.loopType != Layer::LoopNone)
            return say("Compare Displays supports ordinary 2D layers and pegs, without rigs, clones, loops, or driven transforms.");
        if (!l.effects.isEmpty() || l.blend != Layer::BlendNormal || l.antialiasing == Layer::AntialiasVeryHigh
            || l.antialiasExponent != 1.0 || l.tileHorizontal || l.tileVertical || l.linesReshaped() || !l.paletteOverrides.isEmpty())
            return say("This comparison does not run layer effects, blend overrides, tiled images, or special render passes.");
        if (!between(l.opacity, 0, 1) || !point(l.pivot) || !between(l.fov, 0.1, 179.0)
            || !small(l.nearPlane) || !small(l.farPlane) || !between(l.bitmapMultiplier, 0, 8)
            || !between(l.clipX, 0, 64) || !between(l.clipY, 0, 64) || !small(l.minAngle, 36000.0) || !small(l.maxAngle, 36000.0)
            || !budget.keys(l, scene.frameCount()))
            return say("A layer's geometry or keys cannot be rendered as a bounded 2D frame.");
        budget.exposures -= l.cells.size();
        if (budget.exposures < 0 || l.cells.size() > scene.frameCount() || !budget.charge(l.drawings.size()))
            return say("This scene has too many exposures or drawings for a bounded comparison.");
        for (int cell : l.cells)
            if (cell < Layer::kNoDrawing || cell >= l.drawings.size())
                return say("The scene contains an invalid drawing exposure.");

        budget.copies = std::max(1, paintCopies.value(l.id));
        for (auto const& d : l.drawings) {
            if (!d.model.isEmpty() || !d.rig.isEmpty() || !point(d.pivot))
                return say("Compare Displays does not read 3D models or evaluate drawing rigs.");
            if (!budget.charge(d.pictures.size()))
                return say("This scene has too much artwork for a bounded comparison.");
            for (auto const& p : d.pictures)
                if (!budget.picture(p))
                    return say("Only bounded, embedded 8-bit RGB pictures without linked files or custom ICC profiles can be compared.");
            for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
                if (!budget.charge(d.fillsOf(sheet).size() + d.strokesOf(sheet).size()))
                    return say("This scene has too much artwork for a bounded comparison.");
                for (auto const& f : d.fillsOf(sheet)) {
                    // A live boundary rebuild can resample each wall repeatedly and populate the Camera's outline cache.
                    if (f.follows && f.contours.isEmpty())
                        return say("This comparison does not rebuild live fill boundaries.");
                    if (f.texture || !f.color.isValid() || !point(f.gradFrom) || !point(f.gradTo)
                        || !budget.charge(f.outlines.size() + f.contours.size()))
                        return say("This scene contains textured, invalid or overly complex vector fills.");
                    for (auto const& polygon : f.outlines)
                        if (!budget.polygon(polygon))
                            return say("A vector outline exceeds the preview's geometry limit.");
                    for (auto const& contour : f.contours)
                        if (!budget.stroke(contour))
                            return say("A vector contour exceeds the preview's geometry limit.");
                }
                for (auto const& stroke : d.strokesOf(sheet))
                    if (!budget.stroke(stroke))
                        return say("A vector stroke exceeds the preview's geometry limit or uses a texture.");
            }
        }
    }

    for (Layer const& l : scene.layers) {
        QSet<int> seen{l.id};
        int parent = l.parent;
        while (parent) {
            int const at = scene.layerIndex(parent);
            if (at < 0 || seen.contains(parent) || seen.size() >= 8)
                return say("A layer parent chain is missing, cyclic or too deep to compare.");
            seen.insert(parent);
            parent = scene.layers[at].parent;
        }
    }
    int const camera = scene.layerIndex(scene.activeCamera);
    if (scene.activeCamera && (camera < 0 || scene.layers[camera].kind != Layer::Camera))
        return say("The selected scene camera is missing or invalid.");
    auto const lens = scene.cameraTransform(frame);
    if (!affine(lens))
        return say("The scene camera's transform is outside the 2D preview bounds.");
    for (int l = 0; l < scene.layers.size(); ++l)
        if (scene.turned(l, frame) || scene.compositesGroup(l, frame) || !small(scene.depthOf(l, frame))
            || !affine(scene.worldTransform(l, frame) * lens) || !pose(scene.poseOf(l, frame)))
            return say("The sampled camera or layer transform is outside the 2D preview bounds.");
    return {};
}

bool localEffect(GraphNode const& n, int frameCount)
{
    auto const& e = n.effect;
    if ((e.type != Effect::Tint && e.type != Effect::Transparency) || !e.color.isValid()
        || !e.text.isEmpty() || !e.file.isEmpty() || !e.overrideImages.isEmpty() || !e.fromSpace.isEmpty() || !e.toSpace.isEmpty()
        || !between(e.amount, 0, 1) || n.amountKeys.size() > 128)
        return false;
    for (auto i = n.amountKeys.cbegin(); i != n.amountKeys.cend(); ++i)
        if (i.key() < 0 || i.key() >= frameCount || !between(i.value(), 0, 1))
            return false;
    return true;
}

QSize previewSize(Scene const& scene, qsizetype routeNodes)
{
    qsizetype const limit = std::min<qsizetype>(maxPreviewPixels, maxRasterPixels / (routeNodes + 10));
    double const pixels = double(scene.width) * scene.height;
    double const scale = std::min({1.0, double(maxPreviewSide) / std::max(scene.width, scene.height),
                                   std::sqrt(double(limit) / pixels)});
    return QSize(std::max(1, int(std::floor(scene.width * scale))), std::max(1, int(std::floor(scene.height * scale))));
}

} // namespace

Plan prepare(Scene const& scene, int frame, int a, int b)
{
    auto const deny = [](QString const& issue) {
        Plan plan;
        plan.issue = issue;
        return plan;
    };
    auto const& graph = scene.graph;
    if (a <= 0 || b <= 0 || a == b)
        return deny(say("Choose two different top-level Displays."));
    if (graph.nodes.size() > maxNodes || graph.cables.size() > maxCables)
        return deny(say("This graph exceeds the comparison's limit of 48 nodes and 128 cables."));

    if (scene.layers.size() > maxLayers)
        return deny(say("This scene has too many layers for a bounded comparison."));

    QHash<int, int> index, paintCopies;
    for (int i = 0; i < graph.nodes.size(); ++i) {
        auto const& n = graph.nodes[i];
        if (n.id <= 0 || index.contains(n.id))
            return deny(say("The graph contains ambiguous node IDs."));
        if (n.group || n.kind == GraphNode::Group || n.kind == GraphNode::GroupIn || n.kind == GraphNode::GroupOut)
            return deny(say("This version compares flat graphs. Nested groups are not rendered."));
        switch (n.kind) {
        case GraphNode::LayerNode: {
            int const l = scene.layerIndex(n.layer);
            if (l < 0 || n.symbolLayer || n.sheets < 0 || n.sheets > 0xf
                || (scene.layers[l].kind != Layer::DrawingLayer && scene.layers[l].kind != Layer::ColourCard
                    && scene.layers[l].kind != Layer::Peg && scene.layers[l].kind != Layer::Group))
                return deny(say("A graph source is not an ordinary drawing, colour card, or unconnected control."));
            ++paintCopies[n.layer];
            break;
        }
        case GraphNode::Composite:
            if (n.passThrough || n.ports < 1 || n.ports > maxPortCount || n.outputZ < GraphNode::ZLeftmost
                || n.outputZ > GraphNode::ZFromPort || (n.outputZ == GraphNode::ZFromPort && (n.zPort < 0 || n.zPort >= n.ports)))
                return deny(say("This comparison supports bounded bitmap or vector composites, not pass-through or invalid composites."));
            break;
        case GraphNode::Display:
        case GraphNode::Note:
        case GraphNode::Waypoint:
            break;
        case GraphNode::EffectNode:
            if (!localEffect(n, scene.frameCount()))
                return deny(say("Unsupported effect. Only local Tint and Transparency are rendered; no scripts or external effects are run."));
            break;
        default:
            return deny(say("The graph contains an unsupported node type."));
        }
        index.insert(n.id, i);
    }
    int const first = index.value(a, -1), second = index.value(b, -1);
    if (first < 0 || second < 0 || graph.nodes[first].kind != GraphNode::Display || graph.nodes[second].kind != GraphNode::Display)
        return deny(say("One of the chosen top-level Displays is no longer available."));

    QVector<QVector<int>> inputs(graph.nodes.size());
    for (int i = 0; i < graph.nodes.size(); ++i)
        inputs[i].fill(-1, graph.nodes[i].inputs());
    for (auto const& c : graph.cables) {
        int const from = index.value(c.from, -1), to = index.value(c.to, -1);
        if (from < 0 || to < 0 || c.fromPort < 0 || c.fromPort >= graph.nodes[from].outputs()
            || c.toPort < 0 || c.toPort >= inputs[to].size() || inputs[to][c.toPort] != -1)
            return deny(say("The graph contains an invalid port or more than one cable into an input."));
        auto const& source = graph.nodes[from];
        if (source.kind == GraphNode::LayerNode) {
            int const l = scene.layerIndex(source.layer);
            if (scene.layers[l].kind != Layer::DrawingLayer && scene.layers[l].kind != Layer::ColourCard)
                return deny(say("A cable uses a control layer as a picture source. Only drawing and colour-card picture inputs can be compared."));
            auto const& destination = graph.nodes[to];
            // Vector composites may paint the same layer again, rather than reusing a cached node image.
            if (destination.kind == GraphNode::Composite && destination.asVector)
                ++paintCopies[source.layer];
        }
        inputs[to][c.toPort] = from;
    }
    if (inputs[first][0] < 0 || inputs[second][0] < 0)
        return deny(say("Both chosen Displays need an input cable."));

    QVector<int> visits(graph.nodes.size()), depths(graph.nodes.size());
    auto const walk = [&](auto const& self, int node, int level) -> bool {
        if (level > maxDepth || visits[node] < 0)
            return false;
        if (visits[node] > 0)
            return level + depths[node] - 1 <= maxDepth;
        visits[node] = -1;
        int work = 1, maxChildDepth = 0;
        for (int from : inputs[node]) {
            if (from < 0)
                continue;
            if (!self(self, from, level + 1))
                return false;
            work += visits[from];
            maxChildDepth = std::max(maxChildDepth, depths[from]);
            if (work > maxExpandedVisits)
                return false;
        }
        visits[node] = work;
        depths[node] = maxChildDepth + 1;
        return true;
    };
    for (int i = 0; i < graph.nodes.size(); ++i)
        if (!walk(walk, i, 1))
            return deny(say("The graph contains a cycle or expands into too many nested branch visits."));

    if (QString const issue = artworkProblem(scene, frame, paintCopies); !issue.isEmpty())
        return deny(issue);

    auto const isolate = [&](int display) {
        QSet<int> used;
        QVector<int> todo{display};
        while (!todo.isEmpty()) {
            int const node = todo.takeLast();
            if (used.contains(graph.nodes[node].id))
                continue;
            used.insert(graph.nodes[node].id);
            for (int from : inputs[node])
                if (from >= 0)
                    todo.append(from);
        }
        NodeGraph part;
        for (auto const& node : graph.nodes)
            if (used.contains(node.id))
                part.nodes.append(node);
        for (auto const& cable : graph.cables)
            if (used.contains(cable.from) && used.contains(cable.to))
                part.cables.append(cable);
        return part;
    };
    Plan plan;
    plan.outputs = {isolate(first), isolate(second)};
    plan.size = previewSize(scene, std::max(plan.outputs[0].nodes.size(), plan.outputs[1].nodes.size()));
    return plan;
}
}
