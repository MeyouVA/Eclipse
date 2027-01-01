// Eclipse - what there is to know of each kind of effect, in one table: a new kind is an entry of Effect::Type and a row there.
// (Its settings by name are in EffectParams.cpp; what it does to a picture is in Effects::apply.)
#pragma once

#include "model/scene/Effect.h"

#include <QVector>

struct EffectKind {
    enum Trait {
        GraphOnly = 1,      // works only as a node of a graph wired by hand
        TakesMatte = 2,     // as a node, a matte (or another picture) comes in at its second input
        SecondInput = 4,    // as a node, it has a second input that is not a matte
        Trucks = 8,         // may grow and shrink with the depth of its layer
        Percent = 16,       // its amount is a share, 0 to 1
        Softens = 32,       // one of those the Blurs switch of the preferences leaves out
        Timing = 64,        // changes which frame is shown, not the picture
    };
    Effect::Type type;
    char const* file;       // its name in saved scenes: never changed
    char const* name;       // its name in lists
    char const* label;      // its name among the effects of a layer, where that is another
    char const* about;
    char const* category;   // where it is in the Node Library (null: not there)
    char const* menu;       // the menu of the Effects panel it is in ("": at the top; null: not there)
    int traits;
    Effect::Amount amount;

    bool is(int which) const { return (traits & which) != 0; }
    QString shownName() const;
    QString shownLabel() const;
    QString shownAbout() const;
    QString shownCategory() const;
    QString shownMenu() const;

    static EffectKind const& of(Effect::Type type);
    // All of them, in the order the Node Library lists them.
    static QVector<EffectKind> const& all();
    // The type a saved name stands for, -1: none (an effect of a newer version).
    static int typeOf(QString const& file);
};
