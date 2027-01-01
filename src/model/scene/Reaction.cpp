// Eclipse - what a reaction comes to for a value of the layer it follows.
#include "model/scene/Reaction.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double Pose::* kAdded[] = {&Pose::x, &Pose::y, &Pose::z, &Pose::rotation, &Pose::skew, &Pose::rotX, &Pose::rotY};
constexpr double Pose::* kScaled[] = {&Pose::scaleX, &Pose::scaleY, &Pose::opacity};
constexpr double kSame = 1e-6;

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
    Pose out;
    for (auto const field : kAdded)
        out.*field = low.*field + (high.*field - low.*field) * t;
    for (auto const field : kScaled)
        out.*field = low.*field + (high.*field - low.*field) * t;
    return out;
}

void Reaction::put(double at, Pose const& change)
{
    stops.removeIf([at](Stop const& stop) { return std::abs(stop.at - at) < kSame; });
    stops.push_back({at, change});
    std::sort(stops.begin(), stops.end(), [](Stop const& a, Stop const& b) { return a.at < b.at; });
}

Pose Reaction::added(Pose const& own, Pose const& change)
{
    Pose out = own;
    for (auto const field : kAdded)
        out.*field += change.*field;
    for (auto const field : kScaled)
        out.*field *= change.*field;
    out.opacity = std::clamp(out.opacity, 0.0, 1.0);
    return out;
}

Pose Reaction::between(Pose const& from, Pose const& to)
{
    Pose change;
    for (auto const field : kAdded)
        change.*field = to.*field - from.*field;
    for (auto const field : kScaled)
        change.*field = std::abs(from.*field) > 1e-9 ? to.*field / from.*field : 1.0;
    return change;
}

Pose Reaction::stepped(Pose const& own, Pose const& from, Pose const& to)
{
    Pose out = to;
    for (auto const field : kAdded)
        out.*field = own.*field + (to.*field - from.*field);
    for (auto const field : kScaled)
        out.*field = to.*field == from.*field ? own.*field : std::abs(from.*field) > 1e-9 ? own.*field * (to.*field / from.*field) : to.*field;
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
    return true;
}

bool Reaction::sameOtherwise(Pose const& a, Pose const& b)
{
    // (Values of nothing at the end of a list are as good as none.)
    auto bare = [](Pose pose) {
        eachValue([&](char const*, double Pose::* field) { pose.*field = 0.0; });
        auto trim = [](auto& list, auto const& none) {
            while (!list.isEmpty() && list.last() == none)
                list.removeLast();
        };
        trim(pose.quad, QPointF());
        trim(pose.bend, 0.0);
        trim(pose.warp, QPointF());
        trim(pose.handles, QPointF());
        pose.points.removeIf([](PointMove const& p) { return p.by.isNull() && p.in.isNull() && p.out.isNull(); });
        return pose;
    };
    return bare(a) == bare(b);
}
