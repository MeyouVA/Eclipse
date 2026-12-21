// Eclipse - review and repeat a closed, linear 2D peg position cycle without replacing keys.
#include "model/document/Commands.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr int position = Keyframe::PartX | Keyframe::PartY;
constexpr int maxSourceFrames = 120, maxNewFrames = 480, maxNewKeys = 128;
constexpr int maxLayers = 1024, maxPegKeys = 1024, maxChildDrawings = 10000;

bool ordinaryKey(Keyframe const& k)
{
    Pose const& p = k.pose;
    return (k.parts == Keyframe::AllParts || k.parts == position) && k.tween
        && k.easeIn == 0.0 && k.easeOut == 0.0 && k.liftIn == 0.0 && k.liftOut == 0.0
        && k.curves.isEmpty() && k.controls.isEmpty() && k.controlsZ.isEmpty()
        && p.points.isEmpty() && p.handles.isEmpty() && p.quad.isEmpty() && p.warp.isEmpty() && p.bend.isEmpty()
        && p.fx.isEmpty() && p.z == 0.0 && p.rotX == 0.0 && p.rotY == 0.0 && p.fov == 0.0
        && p.constraint == 1.0 && p.deform == 1.0
        && std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= 1000000.0 && std::abs(p.y) <= 1000000.0
        && std::isfinite(p.scaleX) && std::isfinite(p.scaleY) && std::isfinite(p.rotation)
        && std::isfinite(p.skew) && std::isfinite(p.opacity)
        && std::isfinite(k.tension) && std::isfinite(k.continuity) && std::isfinite(k.bias);
}

bool ordinaryBranchLayer(Layer const& layer)
{
    return layer.visible && !layer.locked
        && (layer.kind == Layer::Peg || layer.kind == Layer::DrawingLayer || layer.kind == Layer::Group)
        && !layer.symbolId && !layer.syncGroup && !layer.cloneGroup && layer.links.isEmpty()
        && layer.loopType == Layer::LoopNone && layer.bones.isEmpty() && layer.warp.isEmpty()
        && layer.quad.isEmpty() && layer.skin.isEmpty() && layer.pointDeformer.kind == PointDeformer::None
        && layer.parentBone < 0 && layer.trackers.isEmpty() && !layer.ikNail && !layer.ikTranslateTop
        && layer.embeddedPivot != Layer::PivotOnParentPeg && layer.morphs.isEmpty();
}

bool exactKeys(QVector<Keyframe> const& a, QVector<Keyframe> const& b)
{
    return a.size() == b.size() && std::equal(a.cbegin(), a.cend(), b.cbegin(), [](Keyframe const& x, Keyframe const& y) {
        return x.frame == y.frame && x.parts == y.parts && x.pose == y.pose && x.tween == y.tween
            && x.easeIn == y.easeIn && x.easeOut == y.easeOut && x.liftIn == y.liftIn && x.liftOut == y.liftOut
            && x.tension == y.tension && x.continuity == y.continuity && x.bias == y.bias
            && x.curves == y.curves && x.controls == y.controls && x.controlsZ == y.controlsZ;
    });
}
} // namespace

class RepeatPegCycleCommand final : public QUndoCommand {
public:
    RepeatPegCycleCommand(Document& doc, int layerId, QVector<Keyframe> before, QVector<Keyframe> after)
        : QUndoCommand(Document::tr("Repeat Transform Cycle")), m_doc(doc), m_layerId(layerId),
          m_before(std::move(before)), m_after(std::move(after)) {}
    void redo() override { replace(m_before, m_after); }
    void undo() override { replace(m_after, m_before); }

private:
    void replace(QVector<Keyframe> const& from, QVector<Keyframe> const& to)
    {
        int const at = m_doc.m_scene.layerIndex(m_layerId);
        if (at < 0 || m_doc.m_scene.layers.at(at).kind != Layer::Peg || !exactKeys(m_doc.m_scene.layers.at(at).keys, from))
            return;
        m_doc.m_scene.layers[at].keys = to;
        emit m_doc.changed();
    }

    Document& m_doc;
    int m_layerId;
    QVector<Keyframe> m_before, m_after;
};

Document::PegPositionCycle Document::inspectPegPositionCycle(int layerId, int first, int last, int repeats) const
{
    auto const deny = [](QString issue) {
        PegPositionCycle plan;
        plan.issue = std::move(issue);
        return plan;
    };
    if (insideSymbol() || !m_editGroups.isEmpty() || !m_editKey.isEmpty() || !m_undo.isActive())
        return deny(tr("Finish the current edit and return to the main scene first."));
    if (m_undo.canRedo() || (m_undo.undoLimit() && m_undo.count() >= m_undo.undoLimit()))
        return deny(tr("Repeating this cycle would discard existing Undo or Redo history. No keys were changed."));
    auto const& scene = m_scene;
    int const frames = scene.frameCount();
    if (first < 0 || first >= last || last >= frames)
        return deny(tr("Select two or more scene frames on one peg row in the Timeline."));
    int const period = last - first;
    if (period < 2 || period > maxSourceFrames)
        return deny(tr("Choose a cycle with at least one frame between its ends, up to %1 frames long.").arg(maxSourceFrames));
    if (repeats < 1 || repeats > maxPegCycleRepeats)
        return deny(tr("Choose a supported number of additional repeats."));
    qint64 const newFrames = qint64(period) * repeats;
    if (newFrames > maxNewFrames || last + newFrames >= frames)
        return deny(tr("The repeats do not fit in the existing scene or exceed the %1-frame limit.").arg(maxNewFrames));
    int const end = last + int(newFrames);

    if (scene.layers.size() > maxLayers)
        return deny(tr("This scene has too many layers to review safely."));
    if (!scene.graph.nodes.isEmpty() || !scene.graph.cables.isEmpty() || scene.display || !scene.controllers.isEmpty())
        return deny(tr("Repeat requires an ordinary layer stack without custom nodes or controllers."));

    QHash<int, int> byId;
    QHash<int, QVector<int>> children;
    for (int i = 0; i < scene.layers.size(); ++i) {
        Layer const& layer = scene.layers.at(i);
        if (layer.id <= 0 || byId.contains(layer.id))
            return deny(tr("The scene has ambiguous layer identities."));
        if (!layer.drivers.isEmpty() || layer.constraint.kind != Constraint::None || !layer.constraint.anchors.isEmpty()
            || std::any_of(layer.effects.cbegin(), layer.effects.cend(), [](Effect const& effect) { return effect.enabled; }))
            return deny(tr("This scene uses effects, drivers or constraints that can change how motion is sampled."));
        byId.insert(layer.id, i);
        if (layer.parent > 0)
            children[layer.parent].append(i);
    }
    int const index = byId.value(layerId, -1);
    if (index < 0)
        return deny(tr("Select the exact peg row in the Timeline."));
    auto const& peg = scene.layers.at(index);
    if (peg.kind != Layer::Peg || peg.parent != 0 || !peg.animatable || !scene.shows(index) || !ordinaryBranchLayer(peg))
        return deny(tr("Choose one visible, unlocked, animated peg at the top of the layer stack, without linked transforms or a loop."));
    QVector<int> branch{index};
    int drawingCount = 0;
    // Follow actual parent identities. A root cannot be its own descendant with unique IDs.
    for (qsizetype k = 0; k < branch.size(); ++k) {
        for (int child : children.value(scene.layers.at(branch.at(k)).id)) {
            auto const& layer = scene.layers.at(child);
            if (!ordinaryBranchLayer(layer))
                return deny(tr("Layer %1 (ID %2) is a protected or unsupported child of the peg.").arg(child + 1).arg(layer.id));
            if (layer.drawings.size() > maxChildDrawings - drawingCount
                || std::any_of(layer.drawings.cbegin(), layer.drawings.cend(), [](Drawing const& drawing) {
                    return !drawing.model.isEmpty() || !drawing.rig.isEmpty();
                }))
                return deny(tr("The peg has 3D or rigged artwork, or too many child drawings to review safely."));
            drawingCount += int(layer.drawings.size());
            branch.append(child);
        }
    }

    if (peg.keys.size() > maxPegKeys)
        return deny(tr("This peg has too many stored keys to repeat safely."));
    PegPositionCycle plan;
    plan.layerId = layerId;
    plan.layerIndex = index;
    plan.layerName = peg.name;
    plan.first = first;
    plan.last = last;
    plan.end = end;
    plan.repeats = repeats;
    int previous = -1, forward = -1;
    bool whole = false;
    for (int i = 0; i < peg.keys.size(); ++i) {
        auto const& key = peg.keys.at(i);
        if (key.frame <= previous || key.frame >= frames)
            return deny(tr("The peg's keys are outside the scene or out of order."));
        previous = key.frame;
        if (key.frame > last && key.frame <= end)
            return deny(tr("The destination already has a key at frame %1. No keys can be overwritten.").arg(key.frame + 1));
        if (!ordinaryKey(key))
            return deny(tr("Use ordinary linear 2D position keys, with no held segments, ease, curves or motion paths."));
        whole = whole || key.parts == Keyframe::AllParts;
        if (key.frame >= first && key.frame <= last)
            plan.source.append({key.frame, key.frame, key.pose.x, key.pose.y});
        else if (key.frame > end && forward < 0)
            forward = i;
    }
    if (!whole || plan.source.size() < 2 || plan.source.first().from != first || plan.source.last().from != last)
        return deny(tr("Both ends must be peg keys, and the peg needs a key that sets its whole pose."));
    if (peg.poseAt(first) != peg.poseAt(last))
        return deny(tr("The peg's first and last poses differ. Select a closed motion with matching endpoints."));
    auto const seam = plan.source.last();
    if (std::none_of(plan.source.cbegin(), plan.source.cend(), [&](auto const& k) { return k.x != seam.x || k.y != seam.y; }))
        return deny(tr("The selected keys have no change in Position X or Y to repeat."));
    if (forward >= 0 && (peg.keys.at(forward).pose.x != seam.x || peg.keys.at(forward).pose.y != seam.y))
        return deny(tr("Position changes between the seam and the next key. Repeating would alter motion after the previewed band."));
    if ((plan.source.size() - 1) * repeats > maxNewKeys)
        return deny(tr("Repeat can add up to %1 keys at a time. Use a shorter cycle or fewer repeats.").arg(maxNewKeys));

    // The original ending key is also the next cycle's starting key. Reuse it, with no extra held frame.
    for (int n = 1; n <= repeats; ++n)
        for (qsizetype i = 1; i < plan.source.size(); ++i) {
            auto key = plan.source.at(i);
            key.to += n * period;
            plan.generated.append(key);
        }
    return plan;
}

bool Document::repeatPegPositionCycle(PegPositionCycle const& expected)
{
    auto const current = inspectPegPositionCycle(expected.layerId, expected.first, expected.last, expected.repeats);
    if (!current.issue.isEmpty() || current != expected)
        return false;
    QVector<Keyframe> const before = m_scene.layers.at(current.layerIndex).keys;
    QVector<Keyframe> after;
    after.reserve(before.size() + current.generated.size());
    qsizetype next = 0;
    while (next < before.size() && before.at(next).frame <= current.last)
        after.append(before.at(next++));
    for (auto const& motion : current.generated) {
        Keyframe key;
        key.frame = motion.to;
        // The PartRest and all other channels still interpolate from the exact same original full-pose keys.
        key.parts = position;
        key.pose.x = motion.x;
        key.pose.y = motion.y;
        key.tension = key.continuity = key.bias = 0.0;
        after.append(std::move(key));
    }
    while (next < before.size())
        after.append(before.at(next++));
    pushUndo(new RepeatPegCycleCommand(*this, current.layerId, before, std::move(after)));
    return true;
}
