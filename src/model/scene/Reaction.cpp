// Eclipse - what a reaction comes to for a value of the layer it follows.
#include "model/scene/Reaction.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace {

constexpr double Pose::* kAdded[] = {&Pose::x, &Pose::y, &Pose::z, &Pose::rotation, &Pose::skew, &Pose::rotX, &Pose::rotY};
constexpr double Pose::* kScaled[] = {&Pose::scaleX, &Pose::scaleY, &Pose::opacity};
constexpr double kSame = 1e-6;

template <typename T> T entry(QVector<T> const& list, int i) { return i < list.size() ? list[i] : T(); }

// A pose made value by value: of(whether the value multiplies, that value of each pose given).  A list is as long as the longest.
template <typename Of, typename... Poses> Pose combined(Pose out, Of of, Poses const&... poses)
{
    for (auto const field : kAdded)
        out.*field = of(false, poses.*field...);
    for (auto const field : kScaled)
        out.*field = of(true, poses.*field...);
    Reaction::eachList([&](char const*, auto const list) {
        auto& made = out.*list;
        made.resize(std::max({(poses.*list).size()...}));
        for (int i = 0; i < made.size(); ++i) {
            if constexpr (std::is_same_v<std::decay_t<decltype(made[i])>, double>)
                made[i] = of(false, entry(poses.*list, i)...);
            else
                made[i] = QPointF(of(false, entry(poses.*list, i).x()...), of(false, entry(poses.*list, i).y()...));
        }
    });
    return out;
}

// Noughts at the end of a list say nothing.
void trim(Pose& pose)
{
    Reaction::eachList([&](char const*, auto const list) {
        auto& values = pose.*list;
        while (!values.isEmpty() && values.last() == std::decay_t<decltype(values.last())>())
            values.removeLast();
    });
}

}

Pose Reaction::changeAt(double of) const
{
    Pose low, high;
    double from = rest, to = rest;
    bool below = rest <= of, above = rest >= of;
    for (Stop const& stop : stops) {
        if (stop.at <= of && (!below || stop.at >= from)) {
            low = stop.change;
            from = stop.at;
            below = true;
        }
        if (stop.at >= of && (!above || stop.at <= to)) {
            high = stop.change;
            to = stop.at;
            above = true;
        }
    }
    if (!below)
        return high;
    if (!above || to <= from)
        return low;
    double const t = (of - from) / (to - from);
    Pose out = combined(Pose(), [t](bool, double a, double b) { return a + (b - a) * t; }, low, high);
    trim(out);
    return out;
}

void Reaction::put(double at, Pose const& change)
{
    stops.removeIf([at](Stop const& stop) { return std::abs(stop.at - at) < kSame; });
    stops.push_back({at, change});
    trim(stops.last().change);
    std::sort(stops.begin(), stops.end(), [](Stop const& a, Stop const& b) { return a.at < b.at; });
}

Pose Reaction::added(Pose const& own, Pose const& change)
{
    Pose out = combined(own, [](bool scale, double a, double b) { return scale ? a * b : a + b; }, own, change);
    out.opacity = std::clamp(out.opacity, 0.0, 1.0);
    return out;
}

Pose Reaction::together(Pose const& a, Pose const& b)
{
    return combined(Pose(), [](bool scale, double x, double y) { return scale ? x * y : x + y; }, a, b);
}

Pose Reaction::between(Pose const& from, Pose const& to)
{
    Pose change = combined(Pose(), [](bool scale, double a, double b) {
        return !scale ? b - a : std::abs(a) > 1e-9 ? b / a : 1.0;
    }, from, to);
    trim(change);
    return change;
}

Pose Reaction::stepped(Pose const& own, Pose const& from, Pose const& to)
{
    Pose out = combined(to, [](bool scale, double mine, double a, double b) {
        if (a == b)
            return mine;
        if (mine == a)
            return b;
        return !scale ? mine + (b - a) : std::abs(a) > 1e-9 ? mine * (b / a) : b;
    }, own, from, to);
    // (A list nothing was done to stays the very list it was.)
    eachList([&](char const*, auto const list) {
        if (from.*list == to.*list)
            out.*list = own.*list;
        else if (own.*list == from.*list)
            out.*list = to.*list;
    });
    out.opacity = std::clamp(out.opacity, 0.0, 1.0);
    return out;
}

bool Reaction::nothing(Pose const& change)
{
    for (auto const field : kAdded)
        if (std::abs(change.*field) > kSame)
            return false;
    for (auto const field : kScaled)
        if (std::abs(change.*field - 1.0) > kSame)
            return false;
    bool none = true;
    eachList([&](char const*, auto const list) {
        for (auto const& value : change.*list)
            if constexpr (std::is_same_v<std::decay_t<decltype(value)>, double>)
                none = none && std::abs(value) <= kSame;
            else
                none = none && std::abs(value.x()) <= kSame && std::abs(value.y()) <= kSame;
    });
    return none;
}

bool Reaction::sameOtherwise(Pose const& a, Pose const& b)
{
    auto bare = [](Pose pose) {
        eachValue([&](char const*, double Pose::* field) { pose.*field = 0.0; });
        eachList([&](char const*, auto const list) { (pose.*list).clear(); });
        while (!pose.quad.isEmpty() && pose.quad.last().isNull())
            pose.quad.removeLast();
        pose.points.removeIf([](PointMove const& p) { return p.by.isNull() && p.in.isNull() && p.out.isNull(); });
        return pose;
    };
    return bare(a) == bare(b);
}
