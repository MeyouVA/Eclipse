#include "model/scene/WiredGroupRig.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
QString tr(char const* message)
{
    return QCoreApplication::translate("WiredGroupRig", message);
}

bool finitePoint(QPointF at)
{
    return std::abs(at.x()) <= 1.0e7 && std::abs(at.y()) <= 1.0e7;
}

bool readyLayer(Layer const& layer)
{
    return (layer.kind == Layer::DrawingLayer || layer.kind == Layer::Peg)
        && !layer.showsSymbol() && !layer.bitmap && !layer.bitmapArt && !layer.cloneGroup && !layer.syncGroup
        && !layer.solo && !layer.glue && layer.ink.isEmpty() && layer.soundEffects.isEmpty() && layer.parentBone < 0 && layer.cameraAlignment == Layer::AlignNormal
        && layer.paletteOverrides.isEmpty() && layer.effects.isEmpty() && layer.links.isEmpty()
        && layer.drivers.isEmpty() && layer.constraint.kind == Constraint::None
        && layer.customAttributes.isEmpty() && layer.published.isEmpty()
        && layer.bones.isEmpty() && layer.warp.isEmpty() && layer.quad.isEmpty()
        && layer.pointDeformer.kind == PointDeformer::None && layer.trackers.isEmpty()
        && layer.soundFile.isEmpty() && layer.soundClips.isEmpty() && layer.pictures.isEmpty()
        && layer.soundFrames.isEmpty() && layer.loopType == Layer::LoopNone;
}

bool copyInk(Scene const& source, QColor& colour, int& swatch, int texture)
{
    if (texture != 0)
        return false;
    if (swatch == Scene::kNoSwatch)
        return true;
    Swatch const* const original = source.findSwatch(swatch);
    if (!original || original->kind != Swatch::Solid || original->isTexture() || original->cloneOf
        || original->isProtected || !source.paletteLink(original->palette).isEmpty())
        return false;
    colour = original->color;
    swatch = Scene::kNoSwatch;
    return true;
}

bool copyDrawingInk(Scene const& source, Drawing& drawing)
{
    if (!drawing.model.isEmpty() || !drawing.pictures.isEmpty() || !drawing.rig.isEmpty())
        return false;
    auto line = [&](Stroke& stroke) { return copyInk(source, stroke.color, stroke.swatch, stroke.texture); };
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        for (Stroke& stroke : drawing.strokesOf(sheet))
            if (!line(stroke))
                return false;
        for (Fill& fill : drawing.fillsOf(sheet))
            if (!fill.text.isEmpty() || !copyInk(source, fill.color, fill.swatch, fill.texture)
                || !std::all_of(fill.contours.begin(), fill.contours.end(), line))
                return false;
    }
    return true;
}

template <typename T>
void shiftFrames(QMap<int, T>& values, int frame)
{
    QMap<int, T> shifted;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        shifted.insert(it.key() + frame, it.value());
    values = std::move(shifted);
}
}

std::optional<WiredGroupRig> WiredGroupRig::capture(Scene const& source, int group, QString* error)
{
    auto refuse = [error](QString const& message) -> std::optional<WiredGroupRig> {
        if (error)
            *error = message;
        return std::nullopt;
    };
    auto const* root = source.graph.node(group);
    if (!root || root->kind != GraphNode::Group || root->group || root->outputs() != 1)
        return refuse(tr("Select one top-level graph group with a single output."));
    if (source.width < 1 || source.width > 32768 || source.height < 1 || source.height > 32768
        || source.fps < 1.0 || source.fps > 240.0 || !std::isfinite(source.fps))
        return refuse(tr("This scene's frame size or rate cannot be saved in a wired group."));
    if (source.colourManaged || source.frameCount() > maxFrames
        || std::any_of(source.layers.cbegin(), source.layers.cend(), [](Layer const& layer) { return layer.solo; }))
        return refuse(tr("Save from a scene without colour management or solo marks and with at most 10,000 frames."));

    WiredGroupRig rig;
    rig.m_group = group;
    Scene& piece = rig.m_piece;
    piece.width = source.width;
    piece.height = source.height;
    piece.fps = source.fps;
    piece.layers.clear();
    piece.palette.clear();
    piece.setFrameCount(source.frameCount());
    NodeGraph& graph = piece.graph;
    QSet<int> layerIds;
    int input = 0;
    int output = 0;
    for (GraphNode const& node : source.graph.nodes) {
        if (node.id != group && node.group != group)
            continue;
        if (graph.nodes.size() >= maxNodes || node.id <= 0 || node.id > maxFileId || graph.node(node.id)
            || source.graph.node(node.id) != &node || !finitePoint(node.at)
            || node.ports < 0 || node.ports > maxPorts || node.outPorts < 0 || node.outPorts > maxPorts
            || node.inputs() > maxPorts || node.outputs() > maxPorts)
            return refuse(tr("This group has invalid nodes, IDs, positions or port limits."));
        if (node.kind == GraphNode::LayerNode) {
            int const layer = source.layerIndex(node.layer);
            if (layer < 0 || node.symbolLayer || !readyLayer(source.layers[layer]))
                return refuse(tr("This group uses unsupported artwork or layer dependencies. Use vector layers and pegs without symbols, drivers, linked functions, layer effects or deformers."));
            layerIds.insert(node.layer);
        } else if (node.kind == GraphNode::GroupIn && !input && node.outputs() == root->inputs()) {
            input = node.id;
        } else if (node.kind == GraphNode::GroupOut && !output && node.inputs() == root->outputs()) {
            output = node.id;
        } else if (node.kind == GraphNode::EffectNode) {
            Effect const& effect = node.effect;
            if ((effect.type != Effect::Cutter && effect.type != Effect::Transparency)
                || effect.matte || !effect.file.isEmpty() || !effect.text.isEmpty() || !effect.overrideImages.isEmpty()
                || !effect.overrides.isEmpty())
                return refuse(tr("Only self-contained Cutter and Transparency effects are supported in a wired group."));
            for (auto it = node.amountKeys.cbegin(); it != node.amountKeys.cend(); ++it)
                if (it.key() < 0 || it.key() >= piece.frameCount() || !std::isfinite(it.value()) || it.value() < 0.0)
                    return refuse(tr("An effect key is outside the saved frame range or invalid."));
        } else if (node.id != group && node.kind != GraphNode::Composite
                   && node.kind != GraphNode::Note && node.kind != GraphNode::Waypoint) {
            return refuse(tr("Nested groups, extra input or output nodes, and displays are not supported inside a wired group."));
        }
        graph.nodes.append(node);
    }
    if (!input || !output || layerIds.isEmpty() || layerIds.size() > maxLayers)
        return refuse(tr("A wired group must have its own input and output nodes and between 1 and 96 artwork or peg layers."));

    for (GraphCable const& cable : source.graph.cables) {
        auto const* from = graph.node(cable.from);
        auto const* to = graph.node(cable.to);
        if (!from && !to)
            continue;
        if (cable.from == group && !to) {
            auto const* outside = source.graph.node(cable.to);
            if (outside && !outside->group && cable.fromPort == 0
                && cable.toPort >= 0 && cable.toPort < outside->inputs()) {
                ++rig.m_omittedOutputs;
                continue;
            }
        }
        if (!from || !to || cable.from == group || cable.to == group || cable.from == input)
            return refuse(tr("This group depends on wiring outside it. Disconnect its incoming cables and use only internal picture sources."));
        if (graph.cables.size() >= maxCables || cable.fromPort < 0 || cable.fromPort >= from->outputs()
            || cable.toPort < 0 || cable.toPort >= to->inputs() || graph.into(cable.to, cable.toPort)
            || !to->accepts(cable.toPort, from->portNames.value(cable.fromPort))
            || graph.feeds(cable.to, cable.from)
            || (from->kind == GraphNode::LayerNode && source.layers[source.layerIndex(from->layer)].kind == Layer::Peg))
            return refuse(tr("The group's internal cables include an invalid port, duplicate input or loop."));
        graph.cables.append(cable);
    }
    if (!graph.into(output, 0))
        return refuse(tr("Connect a picture to the group's output before saving it."));
    for (GraphNode const& node : graph.nodes)
        if (node.kind == GraphNode::EffectNode
            && (!graph.into(node.id, 0) || (node.effect.type == Effect::Cutter && !graph.into(node.id, 1))))
            return refuse(tr("Connect the group's picture and matte inputs before saving it."));
    for (Backdrop const& backdrop : source.graph.backdrops)
        if (backdrop.group == group) {
            if (graph.backdrops.size() >= maxNodes || !finitePoint(backdrop.rect.topLeft()) || !finitePoint(backdrop.rect.bottomRight()))
                return refuse(tr("A group backdrop has an invalid position or size."));
            graph.backdrops.append(backdrop);
        }

    for (auto const& controller : source.controllers) {
        if (controller.master || layerIds.contains(controller.selectionOverride)
            || std::any_of(controller.layers.cbegin(), controller.layers.cend(), [&](int id) { return layerIds.contains(id); }))
            return refuse(tr("Scene controllers that may affect this group cannot be saved as part of a wired group."));
    }
    for (Layer const& layer : source.layers) {
        if (!layerIds.contains(layer.id)) {
            if (layerIds.contains(layer.parent))
                return refuse(tr("A layer attached to this group is outside it. Include its node in the group before saving."));
            continue;
        }
        QSet<int> parents{layer.id};
        for (int parent = layer.parent; parent;) {
            if (!layerIds.contains(parent) || parents.contains(parent))
                return refuse(tr("This group has a parent attachment outside it or an invalid parent chain."));
            parents.insert(parent);
            parent = source.layers[source.layerIndex(parent)].parent;
        }
        if (layer.id > maxFileId || piece.layerIndex(layer.id) >= 0 || layer.cells.size() != piece.frameCount()
            || std::any_of(layer.cells.cbegin(), layer.cells.cend(), [&](int draw) { return draw < Layer::kNoDrawing || draw >= layer.drawings.size(); }))
            return refuse(tr("This group's layers have invalid IDs or exposures."));
        auto inRange = [&](int frame) { return frame >= 0 && frame < piece.frameCount(); };
        auto placedMarks = [&](auto const& map) {
            for (auto it = map.cbegin(); it != map.cend(); ++it)
                if (!inRange(it.key()))
                    return false;
            return true;
        };
        if (!std::all_of(layer.keyExposures.cbegin(), layer.keyExposures.cend(), inRange)
            || !placedMarks(layer.frameMarks) || !placedMarks(layer.notes)
            || std::any_of(layer.keys.cbegin(), layer.keys.cend(), [&](Keyframe const& key) { return !inRange(key.frame); })
            || std::any_of(layer.morphs.cbegin(), layer.morphs.cend(), [&](Morph const& morph) { return !inRange(morph.from); }))
            return refuse(tr("A layer key or marker is outside the saved frame range."));
        Layer copy = layer;
        copy.soundStart = 0;
        for (Drawing& drawing : copy.drawings)
            if (!copyDrawingInk(source, drawing))
                return refuse(tr("Wired groups can save editable vector strokes and fills with solid local colours, not pictures, text, paint textures, gradients or protected or linked swatches."));
        piece.layers.append(std::move(copy));
    }
    if (piece.layers.size() != layerIds.size())
        return refuse(tr("A drawing layer referred to by the group is missing."));
    return rig;
}

int WiredGroupRig::prepareInsertion(Scene const& target, int frame, Scene& prepared, QString* error) const
{
    auto refuse = [error](QString const& message) {
        if (error)
            *error = message;
        return 0;
    };
    if (!target.graph.display())
        return refuse(tr("Use Wire the Graph by Hand in the destination and keep a top-level Display node before inserting."));
    if (target.width != m_piece.width || target.height != m_piece.height || target.fps != m_piece.fps || target.colourManaged)
        return refuse(tr("This group needs a destination with the same frame size and frame rate, and without colour management."));
    if (frame < 0 || qint64(frame) + frames() > target.frameCount())
        return refuse(tr("The wired group will not fit from this frame. Move earlier or make room in the destination first."));
    if (qint64(target.frameCount()) * layers() > 4000000 || target.m_nextLayerId <= 0
        || qint64(target.m_nextLayerId) + layers() > std::numeric_limits<int>::max())
        return refuse(tr("There is not enough room to allocate the group's new layers."));
    qint64 next = 1;
    double right = 0.0;
    double top = 0.0;
    for (GraphNode const& node : target.graph.nodes) {
        next = std::max(next, qint64(node.id) + 1);
        if (!node.group) {
            right = std::max(right, node.at.x());
            top = std::min(top, node.at.y());
        }
    }
    const QPointF place(right + 180.0, top);
    if (next + m_piece.graph.nodes.size() > std::numeric_limits<int>::max() || !finitePoint(place))
        return refuse(tr("There is not enough room to allocate the group's new graph nodes."));

    Scene trial = target;
    int const before = int(trial.layers.size());
    if (trial.insert(m_piece, frame) != before || trial.layers.size() != before + layers())
        return refuse(tr("The group's layers could not be added without changing the existing scene."));
    QHash<int, int> layerOf;
    for (int i = 0; i < layers(); ++i) {
        Layer& layer = trial.layers[before + i];
        layerOf.insert(m_piece.layers[i].id, layer.id);
        layer.soundStart = 0;
        for (Drawing& drawing : layer.drawings)
            drawing.editIdentity = nextDrawingIdentity();
        for (int& key : layer.keyExposures)
            key += frame;
        shiftFrames(layer.frameMarks, frame);
        shiftFrames(layer.notes, frame);
    }
    QHash<int, int> nodeOf;
    for (GraphNode const& node : m_piece.graph.nodes)
        nodeOf.insert(node.id, int(next++));
    for (GraphNode node : m_piece.graph.nodes) {
        node.id = nodeOf.value(node.id);
        if (node.group)
            node.group = nodeOf.value(node.group);
        else
            node.at = place;
        if (node.kind == GraphNode::LayerNode)
            node.layer = layerOf.value(node.layer);
        shiftFrames(node.amountKeys, frame);
        trial.graph.nodes.append(std::move(node));
    }
    for (GraphCable wire : m_piece.graph.cables) {
        wire.from = nodeOf.value(wire.from);
        wire.to = nodeOf.value(wire.to);
        trial.graph.cables.append(wire);
    }
    for (Backdrop backdrop : m_piece.graph.backdrops) {
        backdrop.group = nodeOf.value(backdrop.group);
        trial.graph.backdrops.append(std::move(backdrop));
    }
    prepared = std::move(trial);
    return nodeOf.value(m_group);
}
