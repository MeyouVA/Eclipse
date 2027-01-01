// Eclipse - session rig poses for an exact ordinary 2D peg branch.
#include "model/document/CommandsPrivate.h"
#include "model/scene/LayerReferences.h"

#include <QDataStream>
#include <QIODevice>
#include <QLocale>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int maxPegs = 12;
constexpr int maxBranch = 192;
constexpr int channels = Keyframe::PartX | Keyframe::PartY | Keyframe::PartAngle;

struct RigScope {
    QString issue;
    QVector<int> pegs;
};

RigScope refuse(QString const& issue)
{
    return {issue, {}};
}

QString label(Layer const& layer, int index)
{
    return Document::tr("Layer %1: %2").arg(QLocale().toString(index + 1), layer.name);
}

bool bounded(double value)
{
    return std::isfinite(value) && std::abs(value) <= 1e9;
}

bool supportedPose(Pose const& pose)
{
    return bounded(pose.x) && bounded(pose.y) && bounded(pose.rotation)
        && bounded(pose.scaleX) && bounded(pose.scaleY) && bounded(pose.skew) && bounded(pose.opacity)
        && pose.z == 0.0 && pose.rotX == 0.0 && pose.rotY == 0.0 && pose.fov == 0.0
        && pose.points.isEmpty() && pose.handles.isEmpty() && pose.warp.isEmpty()
        && pose.quad.isEmpty() && pose.bend.isEmpty() && pose.fx.isEmpty() && pose.constraint == 1.0 && pose.deform == 1.0;
}

bool supportedLayer(Layer const& layer)
{
    return layer.parent >= 0 && bounded(layer.pivot.x()) && bounded(layer.pivot.y()) && !layer.symbolId && !layer.cloneGroup && !layer.syncGroup
        && !layer.followsLayers() && layer.links.isEmpty() && layer.published.isEmpty() && layer.customAttributes.isEmpty()
        && layer.constraint.kind == Constraint::None && layer.loopType == Layer::LoopNone && layer.parentBone < 0
        && layer.bones.isEmpty() && layer.warp.isEmpty() && layer.quad.isEmpty() && layer.skin.isEmpty() && !layer.pointDeformer.any()
        && layer.trackers.isEmpty() && layer.morphs.isEmpty() && !layer.angleLimited && !layer.ignoreParentScale
        && !layer.glue && layer.embeddedPivot == Layer::PivotNotUsed && layer.cameraAlignment == Layer::AlignNormal
        && std::none_of(layer.effects.cbegin(), layer.effects.cend(), [](Effect const& effect) { return effect.enabled; });
}

bool supportedKeys(Layer const& layer, int frames)
{
    int last = -1;
    for (Keyframe const& key : layer.keys) {
        if (key.frame <= last || key.frame >= frames || !key.parts || (key.parts & ~Keyframe::AllParts)
            || !key.curves.isEmpty() || !key.controls.isEmpty() || !key.controlsZ.isEmpty() || !supportedPose(key.pose)
            || !bounded(key.easeIn) || !bounded(key.easeOut) || !bounded(key.liftIn) || !bounded(key.liftOut))
            return false;
        last = key.frame;
    }
    return true;
}

RigScope inspect(Scene const& scene, QVector<int> const& ids, int frame, bool insideSymbol)
{
    if (insideSymbol || frame < 0 || frame >= scene.frameCount() || ids.size() < 2)
        return refuse(Document::tr("Select at least two main peg rows on one Timeline frame."));
    if (ids.size() > maxPegs)
        return refuse(Document::tr("Select up to %1 pegs for one pose.").arg(maxPegs));
    if (!scene.graph.isEmpty())
        return refuse(Document::tr("This first pose tool uses ordinary layer parenting, not a custom node graph."));

    QHash<int, int> byId;
    QHash<int, QVector<int>> children;
    for (int i = 0; i < scene.layers.size(); ++i) {
        Layer const& layer = scene.layers[i];
        if (layer.id <= 0 || byId.contains(layer.id))
            return refuse(Document::tr("Layer identities are ambiguous. No pose can be applied."));
        byId.insert(layer.id, i);
        children[layer.parent].append(layer.id);
    }
    QSet<int> chosen;
    for (int id : ids) {
        if (chosen.contains(id) || !byId.contains(id))
            return refuse(Document::tr("The selected peg rows no longer belong to this scene."));
        chosen.insert(id);
    }

    int root = 0;
    RigScope scope;
    for (int id : ids) {
        int const at = byId[id];
        Layer const& layer = scene.layers[at];
        if (layer.kind != Layer::Peg || !layer.animatable)
            return refuse(Document::tr("%1 is not an ordinary animatable peg.").arg(label(layer, at)));
        if (!chosen.contains(layer.parent)) {
            if (root)
                return refuse(Document::tr("Select a single connected branch of pegs, including the peg that joins them."));
            root = id;
        }
        // In a partial-only lane the evaluator can inherit unrelated values
        // from all keys. Require an existing rest anchor before adding a part.
        if (std::none_of(layer.keys.cbegin(), layer.keys.cend(), [](Keyframe const& k) { return k.sets(Keyframe::PartRest); }))
            return refuse(Document::tr("%1 needs an ordinary full transform key before it can store a rig pose.").arg(label(layer, at)));
        scope.pegs.append(at);
    }
    if (!root)
        return refuse(Document::tr("The selected pegs do not form a valid parent branch."));
    std::sort(scope.pegs.begin(), scope.pegs.end());

    QSet<int> affected;
    QVector<int> pending = {root};
    for (qsizetype next = 0; next < pending.size(); ++next) {
        if (pending.size() > maxBranch)
            return refuse(Document::tr("This branch has too many dependent layers for one pose."));
        int const id = pending[next];
        if (affected.contains(id))
            return refuse(Document::tr("The selected rig has a circular parent dependency."));
        affected.insert(id);
        int const at = byId[id];
        Layer const& layer = scene.layers[at];
        if (!scene.shows(at) || !scene.inDisplay(at) || layer.locked)
            return refuse(Document::tr("%1 is hidden or locked. No art or keys were changed.").arg(label(layer, at)));
        if ((layer.kind != Layer::Peg && layer.kind != Layer::DrawingLayer && layer.kind != Layer::Group)
            || !supportedLayer(layer) || !supportedKeys(layer, scene.frameCount()))
            return refuse(Document::tr("%1 uses a driver, special transform, or unsupported keys.").arg(label(layer, at)));
        if (std::any_of(layer.drawings.cbegin(), layer.drawings.cend(), [](Drawing const& d) {
                return !d.model.isEmpty() || std::any_of(d.pictures.cbegin(), d.pictures.cend(), [](Picture const& p) { return p.linked; });
            }))
            return refuse(Document::tr("%1 contains a linked picture or model.").arg(label(layer, at)));
        pending += children.value(id);
    }
    for (int id : ids) {
        if (!affected.contains(id))
            return refuse(Document::tr("The selected pegs do not form one parent branch."));
        int parent = scene.layers[byId[id]].parent;
        if (id != root && !chosen.contains(parent))
            return refuse(Document::tr("Include every peg joining the selected branch."));
    }

    // All parents outside the selected root must be inert organizational groups.
    QSet<int> context = affected;
    for (int id = scene.layers[byId[root]].parent; id > 0;) {
        if (!byId.contains(id) || context.contains(id) || context.size() > maxBranch)
            return refuse(Document::tr("The selected rig has an invalid parent chain."));
        context.insert(id);
        int const at = byId[id];
        Layer const& parent = scene.layers[at];
        if (parent.kind != Layer::Group || !parent.keys.isEmpty() || !supportedLayer(parent) || parent.locked || !scene.enabled(at))
            return refuse(Document::tr("The root peg must be under only visible, unlocked, static groups or at the top level."));
        id = parent.parent;
    }

    for (int i = 0; i < scene.layers.size(); ++i) {
        Layer const& layer = scene.layers[i];
        if (std::any_of(affected.cbegin(), affected.cend(), [&](int id) { return LayerReferences::follows(layer, id); })
            || std::any_of(layer.constraint.anchors.cbegin(), layer.constraint.anchors.cend(), [&](int id) { return affected.contains(id); })
            || std::any_of(layer.published.cbegin(), layer.published.cend(), [&](PublishedAttribute const& value) { return affected.contains(value.layer); }))
            return refuse(Document::tr("%1 is driven by the selected branch. Its motion was not changed.").arg(label(layer, i)));
    }
    for (auto const& controller : scene.controllers)
        if (controller.master || std::any_of(controller.layers.cbegin(), controller.layers.cend(), [&](int id) { return context.contains(id); }))
            return refuse(Document::tr("A scene controller can drive this branch. This tool only applies ordinary owned poses."));
    return scope;
}

Document::RigPoseChannels localValues(Layer const& layer, int frame)
{
    Pose const p = layer.poseAt(frame);
    return {layer.id, p.x, p.y, p.rotation};
}

int differences(Document::RigPoseChannels const& a, Document::RigPoseChannels const& b)
{
    return (a.x != b.x ? Keyframe::PartX : 0) | (a.y != b.y ? Keyframe::PartY : 0)
        | (a.rotation != b.rotation ? Keyframe::PartAngle : 0);
}

void take(Pose& p, Document::RigPoseChannels const& values, int parts)
{
    if (parts & Keyframe::PartX) p.x = values.x;
    if (parts & Keyframe::PartY) p.y = values.y;
    if (parts & Keyframe::PartAngle) p.rotation = values.rotation;
}

} // namespace

QByteArray Document::rigPoseLayout() const
{
    // Identity, not text labels or the animated values. Replacing the document
    // is separately observed by resetDone/levelChanged in the owning window.
    QByteArray token;
    QDataStream write(&token, QIODevice::WriteOnly);
    write << qint32(m_scene.width) << qint32(m_scene.height) << qint64(m_scene.layers.size());
    for (auto const& layer : m_scene.layers)
        write << qint32(layer.id) << qint32(layer.parent) << qint32(layer.kind) << layer.pivot;
    return token;
}

Document::RigPoseCapture Document::captureRigPose(QVector<int> const& pegIds, int frame) const
{
    auto const scope = inspect(m_scene, pegIds, frame, insideSymbol());
    RigPoseCapture out;
    out.issue = scope.issue;
    if (!out.issue.isEmpty())
        return out;
    out.layout = rigPoseLayout();
    out.frame = frame;
    for (int at : scope.pegs)
        out.values.append(localValues(m_scene.layers[at], frame));
    return out;
}

Document::RigPoseReview Document::reviewRigPose(RigPoseCapture const& pose, QVector<int> const& pegIds, int frame) const
{
    RigPoseReview out;
    if (!pose.issue.isEmpty() || pose.frame < 0 || pose.layout != rigPoseLayout()) {
        out.issue = tr("This pose belongs to a different scene or layer structure.");
        return out;
    }
    auto const scope = inspect(m_scene, pegIds, frame, insideSymbol());
    out.issue = scope.issue;
    if (!out.issue.isEmpty())
        return out;
    if (pose.values.size() != scope.pegs.size()) {
        out.issue = tr("Select the same peg rows used to capture this pose.");
        return out;
    }
    for (qsizetype i = 0; i < scope.pegs.size(); ++i) {
        int const index = scope.pegs[i];
        Layer const& layer = m_scene.layers[index];
        auto const& stored = pose.values[i];
        if (stored.id != layer.id || !bounded(stored.x) || !bounded(stored.y) || !bounded(stored.rotation)) {
            out.issue = tr("Select the exact same peg rows used to capture this pose.");
            out.pegs.clear();
            return out;
        }
        RigPoseReview::Peg review;
        review.label = label(layer, index);
        review.layer = index;
        review.current = localValues(layer, frame);
        review.proposed = stored;
        review.changes = differences(review.current, stored);
        if (int const at = layer.keyIndex(frame); at >= 0) {
            Keyframe const& there = layer.keys[at];
            // A rest key can supply a pose value even without its explicit bit.
            review.conflicts = review.changes & (there.sets(Keyframe::PartRest) ? channels : there.parts);
        }
        if (review.conflicts && out.issue.isEmpty())
            out.issue = tr("%1 already keys a different pose channel on this frame. Choose another frame.").arg(review.label);
        for (int part : {Keyframe::PartX, Keyframe::PartY, Keyframe::PartAngle})
            if (review.changes & part)
                ++out.changes;
        out.pegs.append(std::move(review));
    }
    if (out.issue.isEmpty() && !out.changes)
        out.issue = tr("These channels already match the saved pose. No keys need to change.");
    return out;
}

bool Document::applyRigPose(RigPoseCapture const& pose, QVector<int> const& pegIds, int frame)
{
    RigPoseReview const plan = reviewRigPose(pose, pegIds, frame);
    if (!plan.issue.isEmpty() || !plan.changes)
        return false;
    Scene after = m_scene;
    for (auto const& peg : plan.pegs) {
        int const parts = peg.changes & channels;
        if (!parts)
            continue;
        Layer& layer = after.layers[peg.layer];
        int const index = layer.keyIndex(frame);
        if (index >= 0) {
            Keyframe& key = layer.keys[index];
            take(key.pose, peg.proposed, parts);
            key.parts |= parts;
        } else {
            Pose made = layer.poseAt(frame);
            take(made, peg.proposed, parts);
            keyOn(layer, frame, made);
            layer.keys[layer.keyIndex(frame)].parts = parts;
        }
    }
    pushUndo(new SceneStateCommand(this, m_scene, std::move(after), tr("Apply Rig Pose")));
    return true;
}
