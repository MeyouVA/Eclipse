// Eclipse - a reaction: how a layer changes as a value of another layer's pose does (an elbow bends: the sleeve follows).
#pragma once

#include "model/scene/Keyframe.h"

#include <QVector>

struct Reaction {
    // What the layer changes by when the other layer's value is `at`: added to its own pose (scales and opacity multiply it).
    struct Stop {
        double at = 0.0;
        Pose change;
        bool operator==(Stop const&) const = default;
    };
    int source = 0;             // the id of the layer reacted to
    int value = 4;              // what of its pose (Driver::Value)
    int bone = -1;              // or how far this bone of it is bent, in place of that value
    double rest = 0.0;          // where that value leaves this layer as it is
    QVector<Stop> stops;        // by `at`, none at rest
    enum Ease { Straight, Smooth, EaseCount };
    int ease = Straight;        // how it goes from one place to the next: in proportion, or gently through them all
    // Follow-through: how many frames it takes to catch up, and how far it swings past before it settles (0.2: a fifth too far).
    static constexpr int kMostLag = 24;
    static constexpr double kMostSwing = 0.9;
    int lag = 0;
    double swing = 0.0;

    bool operator==(Reaction const&) const = default;

    // How much each frame back counts for, this one first; all of them together one whole.
    static QVector<double> followThrough(int lag, double swing);
    // The change for the values reacted to on this frame and those before it (each of them counting as its weight says).
    Pose followed(QVector<double> const& values, QVector<double> const& weights) const;

    // The value reacted to, in a pose of the other layer.
    double read(Pose const& theirs) const;
    bool sameLead(Reaction const& other) const { return source == other.source && value == other.value && bone == other.bone; }

    // The change for a value: in between two stops as `ease` says, past the last one as it is there.
    Pose changeAt(double of) const;
    // A stop there, in place of one that was (nearly) there.
    void put(double at, Pose const& change);

    static bool multiplies(double Pose::* field) { return field == &Pose::scaleX || field == &Pose::scaleY || field == &Pose::opacity; }

    // Every value of a pose a reaction can change, with its name in a file.
    template <typename Visit> static void eachValue(Visit&& visit)
    {
        visit("x", &Pose::x);
        visit("y", &Pose::y);
        visit("z", &Pose::z);
        visit("rotation", &Pose::rotation);
        visit("skew", &Pose::skew);
        visit("rotX", &Pose::rotX);
        visit("rotY", &Pose::rotY);
        visit("scaleX", &Pose::scaleX);
        visit("scaleY", &Pose::scaleY);
        visit("opacity", &Pose::opacity);
    }
    // The same for the lists of a pose: what its bones and the points of its deformers are moved by.
    template <typename Visit> static void eachList(Visit&& visit)
    {
        visit("bend", &Pose::bend);
        visit("warp", &Pose::warp);
        visit("handles", &Pose::handles);
    }

    static Pose added(Pose const& own, Pose const& change);
    // Two changes as one.
    static Pose together(Pose const& a, Pose const& b);
    // The change that makes one pose into another.
    static Pose between(Pose const& from, Pose const& to);
    // The same step as from `from` to `to`, taken from `own`.
    static Pose stepped(Pose const& own, Pose const& from, Pose const& to);
    static bool nothing(Pose const& change);
    // Whether two poses are the same in all that a reaction cannot change: moved drawing points, effects, quadmap corners ...
    static bool sameOtherwise(Pose const& a, Pose const& b);
};
