// Eclipse - atomically move a reviewed block of ordinary transform keys.
#include "model/document/CommandsPrivate.h"
#include "model/scene/LayerReferences.h"

#include <QLocale>

namespace {

constexpr int maxTracks = 12;
constexpr int maxFrames = 240;
constexpr int maxKeys = 128;

QString layerLabel(Layer const& layer, int index)
{
    return Document::tr("Layer %1: %2").arg(QLocale().toString(index + 1), layer.name);
}

bool changesTime(Effect const& effect)
{
    return effect.enabled
        && (effect.type == Effect::HoldTiming || effect.type == Effect::HoldTransformationTiming
            || effect.type == Effect::Retime || effect.type == Effect::RetimeTransformation
            || effect.type == Effect::Loop || effect.type == Effect::LoopTransformation);
}

bool specialLayer(Layer const& layer)
{
    return layer.symbolId || layer.syncGroup || layer.cloneGroup || layer.followsLayers() || !layer.links.isEmpty()
        || layer.constraint.kind != Constraint::None || layer.loopType != Layer::LoopNone
        || !layer.bones.isEmpty() || !layer.warp.isEmpty() || !layer.skin.isEmpty() || layer.pointDeformer.any()
        || layer.parentBone >= 0 || !layer.trackers.isEmpty() || layer.embeddedPivot == Layer::PivotOnParentPeg
        || !layer.morphs.isEmpty() || std::any_of(layer.effects.cbegin(), layer.effects.cend(), changesTime);
}

bool specialPose(Keyframe const& key)
{
    Pose const& p = key.pose;
    return !key.curves.isEmpty() || !key.controls.isEmpty() || !key.controlsZ.isEmpty()
        || !p.points.isEmpty() || !p.handles.isEmpty() || !p.warp.isEmpty() || !p.bend.isEmpty() || !p.quad.isEmpty()
        || !p.fx.isEmpty() || p.constraint != 1.0 || p.deform != 1.0 || p.fov != 0.0 || p.rotX != 0.0 || p.rotY != 0.0;
}

} // namespace

Document::TransformKeyShift Document::inspectTransformKeyShift(QVector<int> const& layerIds, int first, int last) const
{
    auto const deny = [](QString const& reason) {
        TransformKeyShift refused;
        refused.issue = reason;
        return refused;
    };
    Scene const& scene = m_scene;
    int const frames = scene.frameCount();
    if (insideSymbol() || first < 0 || last < first || last >= frames || layerIds.size() < 2)
        return deny(tr("Select a frame span across at least two main layer rows in the Timeline."));
    if (layerIds.size() > maxTracks || last - first >= maxFrames)
        return deny(tr("Select up to %1 layers and %2 frames at a time.").arg(maxTracks).arg(maxFrames));

    QHash<int, int> byId;
    QHash<int, QVector<int>> children;
    for (int i = 0; i < scene.layers.size(); ++i) {
        Layer const& layer = scene.layers[i];
        if (layer.id <= 0 || byId.contains(layer.id))
            return deny(tr("The scene has ambiguous layer identities. No keys can be shifted safely."));
        byId.insert(layer.id, i);
        if (layer.parent > 0)
            children[layer.parent].append(layer.id);
    }

    TransformKeyShift plan;
    plan.first = first;
    plan.last = last;
    plan.sceneFrames = frames;
    QSet<int> affected;
    QVector<int> dependents;
    int keyCount = 0;
    for (int id : layerIds) {
        int const index = byId.value(id, -1);
        if (index < 0 || affected.contains(id))
            return deny(tr("The selected Timeline rows are no longer valid."));
        affected.insert(id);
        dependents.append(id);
        Layer const& layer = scene.layers[index];
        QString const label = layerLabel(layer, index);
        if (layer.kind != Layer::DrawingLayer && layer.kind != Layer::Peg)
            return deny(tr("%1 is not a drawing layer or peg.").arg(label));
        if (!scene.shows(index))
            return deny(tr("%1 is not visible. Show it before shifting its keys.").arg(label));
        for (int ancestor = index, depth = 0; ancestor >= 0;) {
            Layer const& parent = scene.layers[ancestor];
            if (parent.locked)
                return deny(tr("%1 is locked. Unlock it before shifting these keys.").arg(layerLabel(parent, ancestor)));
            if (++depth > 256 || (parent.parent > 0 && !byId.contains(parent.parent)))
                return deny(tr("%1 has an invalid parent chain.").arg(label));
            ancestor = byId.value(parent.parent, -1);
        }
        if (specialLayer(layer))
            return deny(tr("%1 uses linked timing, a rig, or another unsupported transform dependency.").arg(label));

        TransformKeyShift::Track track;
        track.index = index;
        track.label = label;
        int previous = -1;
        for (Keyframe const& key : layer.keys) {
            if (key.frame <= previous || key.frame >= frames)
                return deny(tr("%1 has keyframes outside the scene or out of order.").arg(label));
            previous = key.frame;
            if (specialPose(key))
                return deny(tr("%1 has custom curve handles, motion paths, or non-transform keys.").arg(label));
            if (key.frame < first) {
                track.keyBefore = key.frame;
            } else if (key.frame <= last) {
                if (++keyCount > maxKeys)
                    return deny(tr("Select no more than %1 transform keys at a time.").arg(maxKeys));
                track.keys.append(key.frame);
            } else if (track.keyAfter < 0) {
                track.keyAfter = key.frame;
            }
        }
        if (track.keys.isEmpty())
            return deny(tr("%1 has no transform keys in the selected frames.").arg(label));
        plan.tracks.append(track);
    }

    // Children still inherit their peg's motion. Do not change that motion under a protected or specialised child.
    for (qsizetype i = 0; i < dependents.size(); ++i) {
        for (int child : children.value(dependents[i])) {
            if (affected.contains(child))
                continue;
            int const index = byId[child];
            Layer const& layer = scene.layers[index];
            QString const label = layerLabel(layer, index);
            if (layer.kind == Layer::Camera)
                return deny(tr("%1 follows one of these layers. Camera motion was not changed.").arg(label));
            if (layer.locked || !scene.enabled(index))
                return deny(tr("%1 is a hidden or locked child of a selected layer.").arg(label));
            if ((layer.kind != Layer::Peg && layer.kind != Layer::DrawingLayer && layer.kind != Layer::Group)
                || specialLayer(layer))
                return deny(tr("%1 has an unsupported dependency on a selected layer.").arg(label));
            affected.insert(child);
            dependents.append(child);
        }
    }
    for (int i = 0; i < scene.layers.size(); ++i) {
        Layer const& layer = scene.layers[i];
        if (std::any_of(affected.cbegin(), affected.cend(), [&](int id) { return LayerReferences::follows(layer, id); })
            || std::any_of(layer.constraint.anchors.cbegin(), layer.constraint.anchors.cend(), [&](int id) { return affected.contains(id); }))
            return deny(tr("%1 is driven by one of these transforms. Its timing was not changed.").arg(layerLabel(layer, i)));
    }
    for (Scene::Controller const& controller : scene.controllers)
        if (controller.master || std::any_of(controller.layers.cbegin(), controller.layers.cend(), [&](int id) { return affected.contains(id); }))
            return deny(tr("A controller can affect this motion. Shift Transform Keys only handles ordinary owned keys."));
    for (GraphNode const& node : scene.graph.nodes)
        if (node.kind == GraphNode::EffectNode && changesTime(node.effect))
            return deny(tr("This node graph uses a timing effect. Its motion was not changed."));

    return plan;
}

QString Document::transformKeyShiftConflict(TransformKeyShift const& plan, int by)
{
    if (!plan.issue.isEmpty())
        return plan.issue;
    if (by == 0)
        return tr("Enter a nonzero frame offset.");
    if (qint64(plan.first) + by < 0 || qint64(plan.last) + by >= plan.sceneFrames)
        return tr("The proposed frame span is outside the scene.");
    QLocale const numbers;
    for (auto const& track : plan.tracks) {
        int const stationary = by < 0 ? track.keyBefore : track.keyAfter;
        if (stationary < 0)
            continue;
        qint64 const edge = qint64(by < 0 ? track.keys.front() : track.keys.back()) + by;
        if (edge == stationary)
            return tr("%1 already has an unselected key at frame %2.").arg(track.label, numbers.toString(stationary + 1));
        if ((by < 0 && edge < stationary) || (by > 0 && edge > stationary))
            return tr("The shift would pass an unselected key on %1 at frame %2.").arg(track.label, numbers.toString(stationary + 1));
    }
    return {};
}

bool Document::shiftTransformKeys(QVector<int> const& layerIds, int first, int last, int by)
{
    TransformKeyShift const plan = inspectTransformKeyShift(layerIds, first, last);
    if (!transformKeyShiftConflict(plan, by).isEmpty())
        return false;

    Scene after = m_scene;
    for (auto const& track : plan.tracks)
        for (Keyframe& key : after.layers[track.index].keys)
            if (key.frame >= first && key.frame <= last)
                key.frame += by;

    // This edits only Keyframe::frame; do not normalise unrelated drawing timing or camera values.
    pushUndo(new SceneStateCommand(this, m_scene, std::move(after), tr("Shift Transform Keys")));
    return true;
}
