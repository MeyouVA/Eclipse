// Eclipse - the things a drawing is made of, one by one: their stacking, names, hiding and locking (the Objects view).
#pragma once

#include "model/scene/Drawing.h"
#include "EclipseExport.h"

#include <QString>
#include <QVector>

namespace DrawingObjects {

// Pictures under every sheet (not painted, with no place in the line art's order).
constexpr int kBeneath = -1;

struct Ref {
    enum Kind { PictureKind = -1, FillKind = 0, StrokeKind = 1 };
    int sheet = Drawing::LineSheet;
    int kind = StrokeKind;
    int index = -1;
    bool operator==(Ref const&) const = default;
};

// The sheets from the top down, as the Objects view lists them.
ECLIPSE_MODEL_API QVector<int> sheetsTopDown();
// What a sheet holds, from the bottom up, as it is painted.
ECLIPSE_MODEL_API QVector<Ref> stack(Drawing const& drawing, int sheet);
ECLIPSE_MODEL_API bool valid(Drawing const& drawing, Ref const& ref);
// Whether it keeps its place in the order of its sheet (painted pixels and pictures beneath do not move).
ECLIPSE_MODEL_API bool movable(Drawing const& drawing, Ref const& ref);

ECLIPSE_MODEL_API QString label(Drawing const& drawing, Ref const& ref);
ECLIPSE_MODEL_API bool hidden(Drawing const& drawing, Ref const& ref);
ECLIPSE_MODEL_API bool locked(Drawing const& drawing, Ref const& ref);
ECLIPSE_MODEL_API int group(Drawing const& drawing, Ref const& ref);
ECLIPSE_MODEL_API void setLabel(Drawing& drawing, Ref const& ref, QString const& label);
ECLIPSE_MODEL_API void setHidden(Drawing& drawing, Ref const& ref, bool hidden);
ECLIPSE_MODEL_API void setLocked(Drawing& drawing, Ref const& ref, bool locked);
ECLIPSE_MODEL_API void setGroup(Drawing& drawing, Ref const& ref, int group);
// The name shown: its own, or its kind and its number among things of that kind in its sheet.
ECLIPSE_MODEL_API QString displayName(Drawing const& drawing, Ref const& ref);

// Anything left out of the picture; the drawing without it.
ECLIPSE_MODEL_API bool anyHidden(Drawing const& drawing);
ECLIPSE_MODEL_API Drawing shownPart(Drawing const& drawing);
// Whether the select tools may pick it.
ECLIPSE_MODEL_API bool pickable(Drawing const& drawing, Ref const& ref);

// A group number no group of the sheet has yet.
ECLIPSE_MODEL_API int freeGroup(Drawing const& drawing, int sheet);
// The movable things of a sheet given a new order, from the bottom up (the others stay where they are); false if nothing changed.
ECLIPSE_MODEL_API bool restack(Drawing& drawing, int sheet, QVector<Ref> const& bottomUp);
// These things taken out of the drawing; the others keep their order.
ECLIPSE_MODEL_API void remove(Drawing& drawing, QVector<Ref> const& refs);

}  // namespace DrawingObjects
