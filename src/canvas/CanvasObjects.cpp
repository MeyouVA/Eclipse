// Eclipse - the Camera view's selection as things of the drawing, for the Objects view.
#include "canvas/Canvas.h"
#include "model/scene/DrawingObjects.h"

using DrawingObjects::Ref;

namespace {

Canvas::Art artOf(int sheet)
{
    return sheet == Drawing::ColourSheet ? Canvas::ColourArt : sheet == Drawing::OverlaySheet ? Canvas::OverlayArt
         : sheet == Drawing::UnderlaySheet ? Canvas::UnderlayArt : Canvas::LineArt;
}

// The sheet a picture is listed in; and the art it is picked on (pictures that are not painted lie with the line art).
int listedSheet(Picture const& picture)
{
    return picture.painted ? picture.sheet : picture.order < 0 ? DrawingObjects::kBeneath : int(Drawing::LineSheet);
}

int pickedSheet(Drawing const& drawing, Ref const& ref)
{
    if (ref.kind == Ref::PictureKind)
        return drawing.pictures[ref.index].painted ? drawing.pictures[ref.index].sheet : int(Drawing::LineSheet);
    return ref.sheet;
}

}  // namespace

QVector<Ref> Canvas::selectedObjects() const
{
    QVector<Ref> refs;
    Drawing const* const real = realDrawing();
    if (!real)
        return refs;
    if (bothArtsNow()) {
        // The colour art and, over it, the line art, as one list (see currentDrawing()).
        int const colourFills = int(real->colourFills.size()), colourStrokes = int(real->colourStrokes.size());
        for (int i : m_selFills)
            refs.push_back(i < colourFills ? Ref{Drawing::ColourSheet, Ref::FillKind, i} : Ref{Drawing::LineSheet, Ref::FillKind, i - colourFills});
        for (int i : m_selStrokes)
            refs.push_back(i < colourStrokes ? Ref{Drawing::ColourSheet, Ref::StrokeKind, i} : Ref{Drawing::LineSheet, Ref::StrokeKind, i - colourStrokes});
        for (int i : m_selPictures)
            if (i >= 0 && i < real->pictures.size())
                refs.push_back({listedSheet(real->pictures[i]), Ref::PictureKind, i});
    } else {
        int const sheet = sheetOf(m_art);
        for (int i : m_selFills)
            refs.push_back({sheet, Ref::FillKind, i});
        for (int i : m_selStrokes)
            refs.push_back({sheet, Ref::StrokeKind, i});
        // The line art lists the drawing's own pictures; another art only its painted pixels.
        QVector<int> realIndex;
        for (int i = 0; i < real->pictures.size(); ++i)
            if (m_art == LineArt || (real->pictures[i].painted && real->pictures[i].sheet == sheet))
                realIndex.push_back(i);
        for (int i : m_selPictures)
            if (i >= 0 && i < realIndex.size())
                refs.push_back({listedSheet(real->pictures[realIndex[i]]), Ref::PictureKind, realIndex[i]});
    }
    refs.removeIf([real](Ref const& ref) { return !DrawingObjects::valid(*real, ref); });
    return refs;
}

void Canvas::selectObjects(QVector<Ref> const& wanted)
{
    Drawing const* real = realDrawing();
    QVector<Ref> refs = wanted;
    if (real)
        refs.removeIf([real](Ref const& ref) { return !DrawingObjects::valid(*real, ref); });
    if (!real || refs.isEmpty()) {
        clearSelection();
        return;
    }
    // The art of the first one is worked on (unless both arts are, and it is one of them).
    int const target = pickedSheet(*real, refs.first());
    bool const together = bothArtsNow() && (target == Drawing::ColourSheet || target == Drawing::LineSheet);
    if (!together && sheetOf(m_art) != target)
        setArt(artOf(target));
    real = realDrawing();
    if (!real)
        return;
    bool const both = bothArtsNow();
    int const sheet = sheetOf(m_art);
    QVector<int> strokes, fills, pictures;
    for (Ref const& ref : std::as_const(refs)) {
        int const on = pickedSheet(*real, ref);
        if (both ? on != Drawing::ColourSheet && on != Drawing::LineSheet : on != sheet)
            continue;
        if (ref.kind == Ref::PictureKind) {
            if (both || m_art == LineArt) {
                pictures.push_back(ref.index);
                continue;
            }
            int index = 0;
            for (int i = 0; i < ref.index; ++i)
                index += real->pictures[i].painted && real->pictures[i].sheet == sheet ? 1 : 0;
            pictures.push_back(index);
        } else if (ref.kind == Ref::FillKind) {
            fills.push_back(both && on == Drawing::LineSheet ? int(real->colourFills.size()) + ref.index : ref.index);
        } else {
            strokes.push_back(both && on == Drawing::LineSheet ? int(real->colourStrokes.size()) + ref.index : ref.index);
        }
    }
    setSelection(strokes, fills, pictures);
}
