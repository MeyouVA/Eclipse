// Eclipse - the pose a layer is shown in, stage by stage.
#include "model/scene/ScenePose.h"

#include <QHash>
#include <QVarLengthArray>

#include <algorithm>
#include <cmath>

namespace {

using ScenePose::Asked;
using ScenePose::Stage;

// A layer that is not to turn in space lies flat.
void flatten(Asked const& asked, Pose& pose)
{
    if (!asked.layer.enable3d) {
        pose.rotX = 0.0;
        pose.rotY = 0.0;
    }
}

// The layers whose reactions are being worked out: one met again, round in a ring, is taken as it is without them.
struct Reacting {
    Scene const* scene;
    int layer;
    bool operator==(Reacting const&) const = default;
};
thread_local QVarLengthArray<Reacting, 16> s_reacting;
thread_local int s_following = 0;
thread_local int s_rounds = 0;      // how many of them are parts of rings

// A pose may ask for many frames of the layers it follows, and those for many of theirs: each is worked out once.  It lasts as
// long as the one question that began it, so nothing in the scene changes meanwhile.
struct Remembered {
    struct Key {
        int layer, frame;
        bool dragged = false;
        QVector<int> round;     // what a ring was cut short by: the layers being worked out (nothing: the pose is the same wherever asked)
        bool operator==(Key const&) const = default;
        friend size_t qHash(Key const& k, size_t seed = 0) { return qHashMulti(seed, k.layer, k.frame, k.dragged, k.round); }
    };
    Scene const* scene;
    PoseOverride const* over;
    QHash<Key, Pose> poses;
    QHash<QPair<int, int>, bool> rings;
    int cuts = 0;
};
thread_local Remembered* s_remembered = nullptr;

// The memory this question uses: the one there is, or one of its own.
class Remembering {
public:
    Remembering(Scene const& scene, PoseOverride const* over) : m_mine{&scene, over, {}, {}}, m_before(s_remembered)
    {
        if (!m_before || m_before->scene != &scene || (over && m_before->over != over))
            s_remembered = &m_mine;
    }
    ~Remembering() { s_remembered = m_before; }
    Remembering(Remembering const&) = delete;
    Remembering& operator=(Remembering const&) = delete;

private:
    Remembered m_mine;
    Remembered* m_before;
};

// A ring was cut short here: what comes of it holds only for where it was asked from.
void cut()
{
    if (s_remembered)
        ++s_remembered->cuts;
}

// The values linked to function columns: as the columns have them (not while they are dragged).
void columns(Asked const& asked, Pose& pose)
{
    if (asked.dragged)
        return;
    for (ValueLink const& link : asked.layer.links)
        if (FunctionColumn const* const column = asked.scene.function(link.function)) {
            double const v = column->valueFor(link.value, asked.frame, asked.scene);
            Driver::write(pose, link.value, link.value == Driver::Opacity ? std::clamp(v, 0.0, 1.0) : v);
        }
}

// The values that follow other layers.  (Layers following one another in a ring go no deeper than a few rounds.)
void followers(Asked const& asked, Pose& pose)
{
    int& depth = s_following;
    if (asked.layer.drivers.isEmpty())
        return;
    if (depth >= 8) {
        cut();
        return;
    }
    ++depth;
    for (Driver const& d : asked.layer.drivers) {
        int const from = asked.scene.layerIndex(d.source);
        if (from < 0 || from == asked.index)
            continue;
        Pose const theirs = ScenePose::at(asked.scene, from, asked.frame, asked.over);
        Driver::write(pose, d.value, Driver::read(theirs, d.sourceValue) * d.factor + d.offset);
    }
    --depth;
}

// A layer that is the same on every frame.
bool still(Layer const& layer)
{
    return layer.keys.size() <= 1 && layer.drivers.isEmpty() && layer.reactions.isEmpty() && layer.links.isEmpty();
}

// Whether a layer that is followed follows, by way of others, the one that follows it.
bool inRing(Scene const& scene, int from, int to)
{
    if (scene.layers[from].reactions.isEmpty() && scene.layers[from].drivers.isEmpty())
        return false;
    if (auto const known = s_remembered->rings.constFind({from, to}); known != s_remembered->rings.cend())
        return *known;
    QVector<bool> seen(scene.layers.size(), false);
    QVector<int> next{from};
    bool found = false;
    while (!next.isEmpty() && !found) {
        Layer const& layer = scene.layers[next.takeLast()];
        auto const go = [&](int id) {
            int const other = scene.layerIndex(id);
            found = found || other == to;
            if (other >= 0 && !seen[other]) {
                seen[other] = true;
                next.push_back(other);
            }
        };
        for (Reaction const& r : layer.reactions)
            go(r.source);
        for (Driver const& d : layer.drivers)
            go(d.source);
    }
    s_remembered->rings.insert({from, to}, found);
    return found;
}

// What a reaction that follows through comes to: the change itself goes after the layer, so it can swing past the last place.
Pose followedThrough(Scene const& scene, Reaction const& r, int from, int frame)
{
    QVector<double> const weights = Reaction::followThrough(r.lag, r.swing);
    QVector<double> values, counts;
    values.reserve(weights.size());
    counts.reserve(weights.size());
    for (int n = 1; n < weights.size(); ++n) {
        if (n > 1 && frame - n < 0) {       // (before the first frame it was as it is there)
            counts.last() += weights[n];
            continue;
        }
        int const then = std::max(0, frame - n);
        auto const known = s_remembered->poses.constFind({from, then, false, {}});
        values.push_back(known != s_remembered->poses.cend() ? r.read(*known) : r.read(ScenePose::at(scene, from, then)));
        counts.push_back(weights[n]);
    }
    return r.followed(values, counts);
}

// (Layers that follow one another in a ring do so at once: there is no telling which of them comes after which.)
Pose changeBy(Scene const& scene, Reaction const& r, int from, bool ring, Pose const& theirs, int frame, PoseOverride const* over)
{
    Pose const now = r.changeAt(r.read(theirs));
    if (r.lag <= 0 || ring || (!over && still(scene.layers[from])))
        return now;
    Pose const after = followedThrough(scene, r, from, frame);
    if (!over)
        return after;
    // The layer it follows is being dragged: what that changes is seen at once, or nothing would be.
    Pose const before = r.changeAt(r.read(ScenePose::at(scene, from, frame)));
    return before == now ? after : Reaction::together(after, Reaction::between(before, now));
}

Pose changeOf(Scene const& scene, Layer const& layer, int index, int frame, PoseOverride const* over)
{
    Pose total;
    if (layer.reactions.isEmpty())
        return total;
    if (s_reacting.size() >= 64 || s_reacting.contains(Reacting{&scene, index})) {
        cut();
        return total;
    }
    Remembering const memory(scene, over);
    s_reacting.push_back({&scene, index});
    int read = 0;       // (several values of one layer: its pose worked out once)
    Pose theirs;
    for (Reaction const& r : layer.reactions) {
        int const from = scene.layerIndex(r.source);
        if (from < 0 || from == index)
            continue;
        bool const ring = inRing(scene, from, index);
        if (ring && s_rounds >= 4) {
            cut();
            continue;
        }
        s_rounds += ring;
        if (read != r.source) {
            theirs = ScenePose::at(scene, from, frame, over);
            read = r.source;
        }
        total = Reaction::together(total, changeBy(scene, r, from, ring, theirs, frame, over));
        s_rounds -= ring;
    }
    s_reacting.pop_back();
    return total;
}

// What other layers' values make it do, on top of all that.  (A dragged pose is as shown: it has that in it.)
void reactions(Asked const& asked, Pose& pose)
{
    if (!asked.dragged && !asked.layer.reactions.isEmpty())
        pose = Reaction::added(pose, changeOf(asked.scene, asked.layer, asked.index, asked.frame, asked.over));
}

// Each has the last word over those above it.
constexpr Stage kStages[] = {columns, followers, reactions, flatten};

Pose shownAt(Scene const& scene, int layer, int frame, PoseOverride const* over, bool reacting)
{
    Layer const& l = scene.layers[layer];
    Pose const* const other = over ? over->otherPose(layer, frame) : nullptr;
    bool const main = over && over->layer == layer && over->frame == frame && !over->hasMatrix;
    Pose pose = main ? over->pose : other ? *other : l.poseAt(l.loopedFrame(frame));
    Asked const asked{scene, l, layer, frame, over, main || other != nullptr};
    for (Stage const stage : kStages)
        if (reacting || stage != reactions)
            stage(asked, pose);
    return pose;
}

}

Pose ScenePose::at(Scene const& scene, int layer, int frame, PoseOverride const* over)
{
    Remembered* const memory = s_remembered;
    if (!memory || memory->scene != &scene || (over && over != memory->over))
        return shownAt(scene, layer, frame, over, true);
    Remembered::Key const key{layer, frame, over != nullptr, {}};
    if (auto const known = memory->poses.constFind(key); known != memory->poses.cend())
        return *known;
    Remembered::Key here = key;
    for (Reacting const& r : s_reacting)
        here.round.push_back(r.layer);
    here.round.push_back(-1 - s_following);
    if (auto const known = memory->poses.constFind(here); known != memory->poses.cend()) {
        ++memory->cuts;
        return *known;
    }
    int const cuts = memory->cuts;
    Pose const pose = shownAt(scene, layer, frame, over, true);
    memory->poses.insert(memory->cuts == cuts ? key : here, pose);
    return pose;
}

ScenePose::Kept::Kept(Scene const& scene, PoseOverride const* over)
{
    bool const any = std::any_of(scene.layers.cbegin(), scene.layers.cend(), [](Layer const& layer) { return !layer.reactions.isEmpty(); });
    if (!any || (s_remembered && s_remembered->scene == &scene && (!over || s_remembered->over == over)))
        return;
    m_before = s_remembered;
    m_mine = s_remembered = new Remembered{&scene, over, {}, {}};
}

ScenePose::Kept::~Kept()
{
    if (!m_mine)
        return;
    delete static_cast<Remembered*>(m_mine);
    s_remembered = static_cast<Remembered*>(m_before);
}

Pose ScenePose::reactionChange(Scene const& scene, int layer, int frame, PoseOverride const* over)
{
    return changeOf(scene, scene.layers[layer], layer, frame, over);
}

Pose ScenePose::asShown(Scene const& scene, int layer, int frame, Pose const& own)
{
    return scene.layers[layer].reactions.isEmpty() ? own : Reaction::added(own, reactionChange(scene, layer, frame));
}

ScenePose::Edit ScenePose::ownEdit(Scene const& scene, int layer, int frame, Pose const& from, Pose const& to)
{
    if (scene.layers[layer].reactions.isEmpty())
        return {from, to};
    Pose const own = shownAt(scene, layer, frame, nullptr, false);
    return {own, Reaction::stepped(own, from, to)};
}

Pose ScenePose::ownFor(Scene const& scene, int layer, int frame, Pose const& shown)
{
    Pose const own = scene.layers[layer].poseAt(frame);
    return scene.layers[layer].reactions.isEmpty() ? shown : Reaction::stepped(own, asShown(scene, layer, frame, own), shown);
}

double ScenePose::ownValue(Scene const& scene, int layer, int frame, double Pose::* field, double shown)
{
    Pose const change = reactionChange(scene, layer, frame);
    if (!Reaction::multiplies(field))
        return shown - change.*field;
    double const own = std::abs(change.*field) > 1e-9 ? shown / change.*field : shown;
    return field == &Pose::opacity ? std::clamp(own, 0.0, 1.0) : own;
}

double ScenePose::ownValue(Scene const& scene, int layer, int frame, int value, double shown)
{
    Pose pose;
    Driver::write(pose, value, shown);
    Reaction::eachValue([&](char const*, double Pose::* field) { pose.*field = ownValue(scene, layer, frame, field, pose.*field); });
    return Driver::read(pose, value);
}
