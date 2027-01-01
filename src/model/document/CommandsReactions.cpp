// Eclipse - the document: reactions - recorded from how the layers were posed, and taken away.
#include "model/document/Commands.h"
#include "model/document/CommandsPrivate.h"
#include "model/scene/ScenePose.h"

#include <algorithm>
#include <cmath>

QString Document::recordReaction(Scene const& before, int sourceId, int value, double rest, int frame)
{
    Scene const posed = m_scene;
    int const source = posed.layerIndex(sourceId);
    if (source < 0 || before.layerIndex(sourceId) < 0 || value < 0 || value >= Driver::ValueCount)
        return tr("The layer to react to is not in the scene any more.");
    double const at = Driver::read(posed.poseOf(source, frame), value);
    // The layers posed since: their own keyframes, or the columns their values come from, are not as they were.
    auto columnWas = [&](int id) { return before.function(id); };
    auto moved = [&](Layer const& now, Layer const& was) {
        if (now.keys != was.keys)
            return true;
        for (ValueLink const& link : now.links) {
            FunctionColumn const* const a = posed.function(link.function);
            FunctionColumn const* const b = columnWas(link.function);
            if (a && b && !a->sameValues(*b))
                return true;
        }
        return false;
    };
    auto putBack = [&](Scene& s, int l, Layer const& was) {
        s.layers[l].keys = was.keys;
        for (ValueLink const& link : s.layers[l].links)
            if (FunctionColumn const* const column = columnWas(link.function))
                if (int const index = s.functionIndex(link.function); index >= 0)
                    s.functions[index] = *column;
    };
    QVector<QPair<int, Pose>> changes;
    QVector<int> touched;
    for (int l = 0; l < posed.layers.size(); ++l) {
        int const old = before.layerIndex(posed.layers[l].id);
        if (old < 0 || !moved(posed.layers[l], before.layers[old]))
            continue;
        touched.push_back(l);
        if (l == source)
            continue;
        // What it is without this reaction, the source where it is now; the change is from there to what is seen.
        Scene without = posed;
        putBack(without, l, before.layers[old]);
        without.layers[l].reactions.removeIf([&](Reaction const& r) { return r.source == sourceId && r.value == value; });
        Pose const from = without.poseOf(l, frame), to = posed.poseOf(l, frame);
        if (!Reaction::sameOtherwise(from, to))
            return tr("A reaction moves, turns, scales, leans, fades, bends and warps a layer. %1 also had points of its drawing moved, or its effects or view changed: undo that first.")
                .arg(posed.layers[l].name);
        Pose const change = Reaction::between(from, to);
        changes.push_back({l, change});
    }
    bool const any = std::any_of(changes.cbegin(), changes.cend(), [](auto const& c) { return !Reaction::nothing(c.second); });
    if (!any)
        return tr("Nothing reacts yet: pose another layer as it should be while %1 is like this.").arg(posed.layers[source].name);
    auto const restOf = [&](Layer const& layer) {
        for (Reaction const& r : layer.reactions)
            if (r.source == sourceId && r.value == value)
                return r.rest;
        return rest;
    };
    for (auto const& [l, change] : std::as_const(changes))
        if (!Reaction::nothing(change) && std::abs(at - restOf(posed.layers[l])) < 1e-3)
            return tr("%1 is where it was: change it first, then pose what reacts to it.").arg(posed.layers[source].name);
    apply(tr("Record Reaction"), [&](Scene& s) {
        for (int l : std::as_const(touched))
            putBack(s, l, before.layers[before.layerIndex(s.layers[l].id)]);
        for (auto const& [l, change] : std::as_const(changes)) {
            QVector<Reaction>& all = s.layers[l].reactions;
            auto found = std::find_if(all.begin(), all.end(), [&](Reaction const& r) { return r.source == sourceId && r.value == value; });
            if (found == all.end()) {
                if (Reaction::nothing(change))
                    continue;
                Reaction made;
                made.source = sourceId;
                made.value = value;
                made.rest = rest;
                all.push_back(made);
                found = all.end() - 1;
            }
            found->put(at, change);
        }
    });
    return {};
}

void Document::cancelReaction(Scene const& before)
{
    bool const any = std::any_of(m_scene.layers.cbegin(), m_scene.layers.cend(), [&](Layer const& now) {
        int const old = before.layerIndex(now.id);
        return old >= 0 && before.layers[old].keys != now.keys;
    });
    bool columns = false;
    for (FunctionColumn const& now : m_scene.functions)
        if (FunctionColumn const* const was = before.function(now.id))
            columns = columns || !was->sameValues(now);
    if (!any && !columns)
        return;
    apply(tr("Put Poses Back"), [&](Scene& s) {
        for (Layer& layer : s.layers)
            if (int const old = before.layerIndex(layer.id); old >= 0)
                layer.keys = before.layers[old].keys;
        for (FunctionColumn& now : s.functions)
            if (FunctionColumn const* const was = before.function(now.id))
                now = *was;
    });
}

void Document::removeReaction(int layer, int reaction, int stop)
{
    if (layer < 0 || layer >= m_scene.layers.size() || reaction < 0 || reaction >= m_scene.layers[layer].reactions.size()
        || stop >= m_scene.layers[layer].reactions[reaction].stops.size())
        return;
    apply(tr("Remove Reaction"), [&](Scene& s) {
        QVector<Reaction>& all = s.layers[layer].reactions;
        if (stop >= 0)
            all[reaction].stops.removeAt(stop);
        if (stop < 0 || all[reaction].stops.isEmpty())
            all.removeAt(reaction);
    });
}
