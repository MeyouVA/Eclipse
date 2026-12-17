// Eclipse - the things a drawing is made of, one by one: their stacking, names, hiding and locking.
#include "model/scene/DrawingObjects.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <algorithm>

namespace DrawingObjects {

namespace {

QString tr(char const* text)
{
    return QCoreApplication::translate("DrawingObjects", text);
}

bool beneath(Picture const& picture)
{
    return !picture.painted && picture.order < 0;
}

bool placed(Picture const& picture)
{
    return !picture.painted && picture.order >= 0;
}

template <class Visit>
auto visit(Drawing& drawing, Ref const& ref, Visit visitor)
{
    if (ref.kind == Ref::PictureKind)
        return visitor(drawing.pictures[ref.index]);
    if (ref.kind == Ref::FillKind)
        return visitor(drawing.fillsOf(ref.sheet)[ref.index]);
    return visitor(drawing.strokesOf(ref.sheet)[ref.index]);
}

template <class Visit>
auto visit(Drawing const& drawing, Ref const& ref, Visit visitor)
{
    return visit(const_cast<Drawing&>(drawing), ref, visitor);
}

}  // namespace

QVector<int> sheetsTopDown()
{
    return {Drawing::OverlaySheet, Drawing::LineSheet, Drawing::ColourSheet, Drawing::UnderlaySheet, kBeneath};
}

QVector<Ref> stack(Drawing const& drawing, int sheet)
{
    QVector<Ref> refs;
    if (sheet == kBeneath) {
        for (int i = 0; i < drawing.pictures.size(); ++i)
            if (beneath(drawing.pictures[i]))
                refs.push_back({sheet, Ref::PictureKind, i});
        return refs;
    }
    if (sheet < 0 || sheet >= Drawing::SheetCount)
        return refs;
    for (int i = 0; i < drawing.pictures.size(); ++i)
        if (drawing.pictures[i].painted && drawing.pictures[i].sheet == sheet)
            refs.push_back({sheet, Ref::PictureKind, i});
    // As the Camera view paints a sheet: by order, areas under lines of the same place, each list in its own order.
    struct Item {
        int order;
        Ref ref;
    };
    QVector<Item> items;
    QVector<Fill> const& fills = drawing.fillsOf(sheet);
    QVector<Stroke> const& strokes = drawing.strokesOf(sheet);
    for (int i = 0; i < fills.size(); ++i)
        items.push_back({fills[i].order, {sheet, Ref::FillKind, i}});
    for (int i = 0; i < strokes.size(); ++i)
        items.push_back({strokes[i].order, {sheet, Ref::StrokeKind, i}});
    if (sheet == Drawing::LineSheet)
        for (int i = 0; i < drawing.pictures.size(); ++i)
            if (placed(drawing.pictures[i]))
                items.push_back({drawing.pictures[i].order, {sheet, Ref::PictureKind, i}});
    std::stable_sort(items.begin(), items.end(), [](Item const& a, Item const& b) {
        return a.order != b.order ? a.order < b.order : a.ref.kind != b.ref.kind ? a.ref.kind < b.ref.kind : a.ref.index < b.ref.index;
    });
    for (Item const& item : std::as_const(items))
        refs.push_back(item.ref);
    return refs;
}

bool valid(Drawing const& drawing, Ref const& ref)
{
    if (ref.index < 0)
        return false;
    if (ref.kind == Ref::PictureKind)
        return ref.index < drawing.pictures.size();
    if (ref.sheet < 0 || ref.sheet >= Drawing::SheetCount)
        return false;
    return ref.kind == Ref::FillKind ? ref.index < drawing.fillsOf(ref.sheet).size() : ref.index < drawing.strokesOf(ref.sheet).size();
}

bool movable(Drawing const& drawing, Ref const& ref)
{
    return valid(drawing, ref) && (ref.kind != Ref::PictureKind || placed(drawing.pictures[ref.index]));
}

QString label(Drawing const& drawing, Ref const& ref)
{
    return valid(drawing, ref) ? visit(drawing, ref, [](auto const& thing) { return thing.label; }) : QString();
}

bool hidden(Drawing const& drawing, Ref const& ref)
{
    return valid(drawing, ref) && visit(drawing, ref, [](auto const& thing) { return thing.hidden; });
}

bool locked(Drawing const& drawing, Ref const& ref)
{
    return valid(drawing, ref) && visit(drawing, ref, [](auto const& thing) { return thing.locked; });
}

int group(Drawing const& drawing, Ref const& ref)
{
    if (!valid(drawing, ref) || ref.kind == Ref::PictureKind)
        return 0;
    return ref.kind == Ref::FillKind ? drawing.fillsOf(ref.sheet)[ref.index].group : drawing.strokesOf(ref.sheet)[ref.index].group;
}

void setLabel(Drawing& drawing, Ref const& ref, QString const& label)
{
    if (valid(drawing, ref))
        visit(drawing, ref, [&label](auto& thing) { thing.label = label; });
}

void setHidden(Drawing& drawing, Ref const& ref, bool hidden)
{
    if (valid(drawing, ref))
        visit(drawing, ref, [hidden](auto& thing) { thing.hidden = hidden; });
}

void setLocked(Drawing& drawing, Ref const& ref, bool locked)
{
    if (valid(drawing, ref))
        visit(drawing, ref, [locked](auto& thing) { thing.locked = locked; });
}

void setGroup(Drawing& drawing, Ref const& ref, int group)
{
    if (!valid(drawing, ref) || ref.kind == Ref::PictureKind)
        return;
    if (ref.kind == Ref::FillKind)
        drawing.fillsOf(ref.sheet)[ref.index].group = group;
    else
        drawing.strokesOf(ref.sheet)[ref.index].group = group;
}

QString displayName(Drawing const& drawing, Ref const& ref)
{
    if (!valid(drawing, ref))
        return QString();
    if (QString const own = label(drawing, ref).trimmed(); !own.isEmpty())
        return own;
    if (ref.kind == Ref::PictureKind) {
        Picture const& picture = drawing.pictures[ref.index];
        if (picture.painted)
            return tr("Bitmap");
        if (QString const file = QFileInfo(picture.file).completeBaseName(); !file.isEmpty())
            return file;
        return tr("Picture %1").arg(ref.index + 1);
    }
    if (ref.kind == Ref::FillKind) {
        Fill const& fill = drawing.fillsOf(ref.sheet)[ref.index];
        if (!fill.text.isEmpty()) {
            QString text = fill.text.simplified();
            if (text.size() > 24)
                text = text.left(23) + QChar(0x2026);
            return tr("Text \"%1\"").arg(text);
        }
        return tr("Paint %1").arg(ref.index + 1);
    }
    return tr("Line %1").arg(ref.index + 1);
}

bool anyHidden(Drawing const& drawing)
{
    for (Picture const& picture : drawing.pictures)
        if (picture.hidden)
            return true;
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        for (Fill const& fill : drawing.fillsOf(sheet))
            if (fill.hidden)
                return true;
        for (Stroke const& stroke : drawing.strokesOf(sheet))
            if (stroke.hidden)
                return true;
    }
    return false;
}

Drawing shownPart(Drawing const& drawing)
{
    Drawing shown = drawing;
    shown.pictures.removeIf([](Picture const& picture) { return picture.hidden; });
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        shown.fillsOf(sheet).removeIf([](Fill const& fill) { return fill.hidden; });
        shown.strokesOf(sheet).removeIf([](Stroke const& stroke) { return stroke.hidden; });
    }
    return shown;
}

bool pickable(Drawing const& drawing, Ref const& ref)
{
    return valid(drawing, ref) && !hidden(drawing, ref) && !locked(drawing, ref);
}

int freeGroup(Drawing const& drawing, int sheet)
{
    int free = 1;
    if (sheet < 0 || sheet >= Drawing::SheetCount)
        return free;
    for (Fill const& fill : drawing.fillsOf(sheet))
        free = std::max(free, fill.group + 1);
    for (Stroke const& stroke : drawing.strokesOf(sheet))
        free = std::max(free, stroke.group + 1);
    return free;
}

bool restack(Drawing& drawing, int sheet, QVector<Ref> const& bottomUp)
{
    QVector<Ref> before = stack(drawing, sheet);
    before.removeIf([&drawing](Ref const& ref) { return !movable(drawing, ref); });
    QVector<Ref> after;
    for (Ref const& ref : bottomUp)
        if (ref.sheet == sheet && before.contains(ref) && !after.contains(ref))
            after.push_back(ref);
    // (Whatever the new order leaves out stays on top, as it was.)
    for (Ref const& ref : std::as_const(before))
        if (!after.contains(ref))
            after.push_back(ref);
    if (after == before)
        return false;
    int place = 0;
    for (Ref const& ref : std::as_const(after)) {
        visit(drawing, ref, [&place](auto& thing) { thing.order = place; });
        ++place;
    }
    return true;
}

void remove(Drawing& drawing, QVector<Ref> const& refs)
{
    QVector<Ref> sorted;
    for (Ref const& ref : refs)
        if (valid(drawing, ref) && !sorted.contains(ref))
            sorted.push_back(ref);
    // From the last index back, so the earlier ones stay where they are.
    std::sort(sorted.begin(), sorted.end(), [](Ref const& a, Ref const& b) { return a.index > b.index; });
    for (Ref const& ref : std::as_const(sorted)) {
        if (ref.kind == Ref::PictureKind)
            drawing.pictures.removeAt(ref.index);
        else if (ref.kind == Ref::FillKind)
            drawing.fillsOf(ref.sheet).removeAt(ref.index);
        else
            drawing.strokesOf(ref.sheet).removeAt(ref.index);
    }
}

}  // namespace DrawingObjects
