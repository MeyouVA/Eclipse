// Eclipse - what a reaction comes to for a value of the layer it follows.
#include "model/scene/Reaction.h"

#include "model/scene/Layer.h"

#include <QHash>
#include <QVarLengthArray>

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

// The places a reaction goes through, rest among them.
struct Place {
    double at;
    Pose const* change;
};
using Places = QVarLengthArray<Place, 8>;

Places placesOf(Reaction const& r)
{
    static Pose const none;
    Places places;
    bool rested = false;
    for (Reaction::Stop const& stop : r.stops) {
        if (!rested && r.rest <= stop.at) {
            if (r.rest < stop.at)
                places.append({r.rest, &none});
            rested = true;
        }
        places.append({stop.at, &stop.change});
    }
    if (!rested)
        places.append({r.rest, &none});
    return places;
}

// The last of them at or before a value; -1: it is before them all.
int lastAt(Places const& places, double of)
{
    int k = int(places.size()) - 1;
    while (k >= 0 && places[k].at > of)
        --k;
    return k;
}

// How steeply a smooth reaction goes through a place: level at the first and the last, and never so that it goes past one.
Pose slopeAt(Places const& places, int k)
{
    if (k == 0 || k + 1 == places.size())
        return combined(Pose(), [](bool, double) { return 0.0; }, *places[k].change);
    double const h0 = places[k].at - places[k - 1].at, h1 = places[k + 1].at - places[k].at;
    return combined(Pose(), [h0, h1](bool, double before, double here, double after) {
        double const s0 = (here - before) / h0, s1 = (after - here) / h1;
        return s0 * s1 <= 0.0 ? 0.0 : 3.0 * (h0 + h1) / ((2.0 * h1 + h0) / s0 + (h1 + 2.0 * h0) / s1);
    }, *places[k - 1].change, *places[k].change, *places[k + 1].change);
}

}

double Reaction::read(Pose const& theirs) const
{
    return bone >= 0 ? theirs.bend.value(bone) : Driver::read(theirs, value);
}

Pose Reaction::changeAt(double of) const
{
    Places const places = placesOf(*this);
    int const k = lastAt(places, of);
    if (k < 0)
        return *places.first().change;
    if (k + 1 == places.size() || places[k].at == of)
        return *places[k].change;
    double const wide = places[k + 1].at - places[k].at, t = (of - places[k].at) / wide, u = 1.0 - t;
    Pose out;
    if (ease != Smooth)
        out = combined(Pose(), [t](bool, double a, double b) { return a + (b - a) * t; }, *places[k].change, *places[k + 1].change);
    else
        out = combined(Pose(), [&](bool, double a, double b, double off, double on) {
            return a + (b - a) * t * t * (3.0 - 2.0 * t) + wide * (off * t * u * u - on * t * t * u);
        }, *places[k].change, *places[k + 1].change, slopeAt(places, k), slopeAt(places, k + 1));
    trim(out);
    return out;
}

QVector<double> Reaction::followThrough(int lag, double swing)
{
    if (lag <= 0)
        return {1.0};
    lag = std::min(lag, kMostLag);
    swing = std::clamp(swing, 0.0, kMostSwing);
    static thread_local QHash<QPair<int, double>, QVector<double>> made;
    if (auto const found = made.constFind({lag, swing}); found != made.cend())
        return *found;
    // A weight on a spring that is pulled to a new place at once: how near it is after a time.
    double const ln = swing < 0.005 ? 0.0 : std::log(swing), pi = 3.14159265358979323846;
    double const damping = ln == 0.0 ? 1.0 : -ln / std::sqrt(pi * pi + ln * ln), turn = std::sqrt(1.0 - damping * damping);
    auto left = [&](double t) {
        return ln == 0.0 ? (1.0 + t) * std::exp(-t) : std::exp(-damping * t) * (std::cos(turn * t) + damping / turn * std::sin(turn * t));
    };
    // (Caught up: nine tenths of the way there.)
    double arrives = 0.0;
    while (left(arrives) > 0.1)
        arrives += 0.01;
    double const step = arrives / lag;
    constexpr int kMostFrames = 120;
    int frames = lag;
    while (frames < kMostFrames && (ln == 0.0 ? left(frames * step) : std::exp(-damping * frames * step) / turn) > 0.002)
        ++frames;
    QVector<double> weights{0.0};
    double was = 0.0;
    for (int n = 1; n <= frames; ++n) {
        // (Whatever is still left of it dies away by the last frame: it settles just where it should.)
        double const u = double(n) / frames, calm = (1.0 - u * u * u * u) * (1.0 - u * u * u * u);
        double const now = 1.0 - left(n * step) * calm;
        weights.push_back(now - was);
        was = now;
    }
    if (made.size() > 64)
        made.clear();
    return *made.insert({lag, swing}, weights);
}

Pose Reaction::followed(QVector<double> const& values, QVector<double> const& weights) const
{
    if (values.isEmpty() || std::all_of(values.cbegin(), values.cend(), [&](double v) { return v == values.first(); }))
        return changeAt(values.isEmpty() ? rest : values.first());
    // What each place, and the slope there, counts for in all; then the poses are added up once.
    Places const places = placesOf(*this);
    QVarLengthArray<double, 8> counts(places.size()), slopes(places.size());
    std::fill(counts.begin(), counts.end(), 0.0);
    std::fill(slopes.begin(), slopes.end(), 0.0);
    for (int n = 0; n < values.size(); ++n) {
        double const w = weights[n];
        int const k = lastAt(places, values[n]);
        if (k < 0 || k + 1 == places.size()) {
            counts[std::max(0, k)] += w;
            continue;
        }
        double const wide = places[k + 1].at - places[k].at, t = (values[n] - places[k].at) / wide, u = 1.0 - t;
        double const on = ease == Smooth ? t * t * (3.0 - 2.0 * t) : t;
        counts[k] += w * (1.0 - on);
        counts[k + 1] += w * on;
        if (ease == Smooth) {
            slopes[k] += w * wide * t * u * u;
            slopes[k + 1] -= w * wide * t * t * u;
        }
    }
    // (From the first place on: what is the same at all of them stays just that.)
    Pose const& base = *places.first().change;
    Pose total = base;
    bool turned = false;
    for (int k = 0; k < places.size(); ++k) {
        double const c = counts[k], d = slopes[k];
        turned = turned || places[k].change->scaleX < 0.0 || places[k].change->scaleY < 0.0;
        if (c != 0.0 && k > 0)
            total = combined(Pose(), [c](bool, double sum, double here, double first) { return sum + c * (here - first); }, total, *places[k].change, base);
        if (d != 0.0)
            total = combined(Pose(), [d](bool, double sum, double slope) { return sum + d * slope; }, total, slopeAt(places, k));
    }
    // (Swinging past never turns a layer over.)
    if (!turned) {
        total.scaleX = std::max(0.0, total.scaleX);
        total.scaleY = std::max(0.0, total.scaleY);
    }
    total.opacity = std::max(0.0, total.opacity);
    trim(total);
    return total;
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
