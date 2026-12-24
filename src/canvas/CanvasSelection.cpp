// Eclipse - the Camera view: the Select tool - what is selected, its box and handles.
#include "canvas/Canvas.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <QSet>

#include "model/document/Commands.h"
#include "render/effects/Effects.h"

void Canvas::setSelection(QVector<int> const& strokes, QVector<int> const& fills, QVector<int> const& pictures)
{
    QVector<int> allStrokes = strokes, allFills = fills;
    QVector<int> allPictures = pictures;
    // (Only what the drawing has.)
    if (Drawing const* const d = currentDrawing()) {
        allStrokes.removeIf([d](int i) { return i < 0 || i >= d->strokes.size(); });
        allFills.removeIf([d](int i) { return i < 0 || i >= d->fills.size(); });
    }
    std::sort(allPictures.begin(), allPictures.end());
    // What is grouped with something picked is picked too.
    if (Drawing const* const d = currentDrawing()) {
        QVector<int> groups;
        for (int i : strokes)
            if (i >= 0 && i < d->strokes.size() && d->strokes[i].group != 0 && !groups.contains(d->strokes[i].group))
                groups.push_back(d->strokes[i].group);
        for (int i : fills)
            if (i >= 0 && i < d->fills.size() && d->fills[i].group != 0 && !groups.contains(d->fills[i].group))
                groups.push_back(d->fills[i].group);
        if (!groups.isEmpty()) {
            for (int i = 0; i < d->strokes.size(); ++i)
                if (groups.contains(d->strokes[i].group) && !allStrokes.contains(i))
                    allStrokes.push_back(i);
            for (int i = 0; i < d->fills.size(); ++i)
                if (groups.contains(d->fills[i].group) && !allFills.contains(i))
                    allFills.push_back(i);
        }
    }
    // Hidden and locked things (the Objects view) are never picked.
    if (Drawing const* const d = currentDrawing()) {
        allStrokes.removeIf([d](int i) { return i >= 0 && i < d->strokes.size() && (d->strokes[i].hidden || d->strokes[i].locked); });
        allFills.removeIf([d](int i) { return i >= 0 && i < d->fills.size() && (d->fills[i].hidden || d->fills[i].locked); });
        allPictures.removeIf([d](int i) { return i >= 0 && i < d->pictures.size() && (d->pictures[i].hidden || d->pictures[i].locked); });
    }
    std::sort(allStrokes.begin(), allStrokes.end());
    std::sort(allFills.begin(), allFills.end());
    if (allStrokes == m_selStrokes && allFills == m_selFills && allPictures == m_selPictures)
        return;
    m_selStrokes = allStrokes;
    m_selFills = allFills;
    m_selPictures = allPictures;
    std::sort(m_selStrokes.begin(), m_selStrokes.end());
    std::sort(m_selFills.begin(), m_selFills.end());
    update();
    emit selectionChanged();
}

void Canvas::clearSelection()
{
    setSelection({}, {});
}

void Canvas::selectAll()
{
    Drawing const* const d = currentDrawing();
    if (!d || !selecting())
        return;
    QVector<int> strokes, fills;
    for (int i = 0; i < d->strokes.size(); ++i)
        strokes.push_back(i);
    for (int i = 0; i < d->fills.size(); ++i)
        fills.push_back(i);
    QVector<int> pictures;
    for (int i = 0; i < d->pictures.size(); ++i)
        if (pictureHere(d->pictures[i]))
            pictures.push_back(i);
    setSelection(strokes, fills, pictures);
}

QRectF Canvas::selectionBounds() const
{
    if (!currentDrawing())
        return {};
    Drawing const view = selectionDrawing();
    Drawing const* const d = &view;
    QRectF r;
    if (!d)
        return r;
    auto add = [&r](QRectF const& b) { r = r.isNull() ? b : r.united(b); };
    for (int i : m_selStrokes)
        if (i >= 0 && i < d->strokes.size())
            add(d->strokes[i].bounds());
    for (int i : m_selFills)
        if (i >= 0 && i < d->fills.size())
            add(d->fills[i].bounds());
    if (picturesHere())
        for (int i : m_selPictures)
            if (i >= 0 && i < d->pictures.size())
                add(d->pictures[i].bounds());
    return r;
}

QPointF Canvas::handlePos(Handle handle, QRectF const& b) const
{
    switch (handle) {
    case TopLeft:
        return b.topLeft();
    case TopRight:
        return b.topRight();
    case BottomRight:
        return b.bottomRight();
    case BottomLeft:
        return b.bottomLeft();
    case Rotate:
        return QPointF(b.center().x(), b.top() - 28.0 / m_zoom);  // a fixed distance on screen
    case TopSide:
        return QPointF(b.center().x(), b.top());
    case RightSide:
        return QPointF(b.right(), b.center().y());
    case BottomSide:
        return QPointF(b.center().x(), b.bottom());
    case LeftSide:
        return QPointF(b.left(), b.center().y());
    default:
        return b.center();
    }
}

QPointF Canvas::selectionCorner(int corner) const
{
    if (!hasSelection() || corner < 0 || corner > 3)
        return QPointF(-1, -1);
    static Handle const corners[4] = {TopLeft, TopRight, BottomRight, BottomLeft};
    return layerViewTransform().map(handlePos(corners[corner], selectionBounds()));
}

Canvas::Handle Canvas::handleAt(QPointF widgetPos) const
{
    if (!hasSelection() || (m_hideManipulator && m_tool == Select))
        return NoHandle;
    QRectF const bounds = selectionBounds();
    QTransform const view = layerViewTransform();
    for (Handle h : {Rotate, TopLeft, TopRight, BottomRight, BottomLeft}) {
        if (h == Rotate && m_tool == Perspective)
            continue;       // that tool pulls corners only
        QPointF const p = view.map(handlePos(h, bounds));
        if (std::abs(p.x() - widgetPos.x()) <= 7 && std::abs(p.y() - widgetPos.y()) <= 7)
            return h;
    }
    return NoHandle;
}

bool Canvas::aligns() const
{
    return m_tool == Select && m_snapping && m_snapAlign;
}

namespace {

double distanceToLine(QVector<QPointF> const& line, QPointF q)
{
    double best = std::numeric_limits<double>::max();
    for (int k = 0; k + 1 < line.size(); ++k) {
        QPointF const a = line[k], ab = line[k + 1] - a;
        double const length = QPointF::dotProduct(ab, ab);
        double const t = length > 1e-12 ? std::clamp(QPointF::dotProduct(q - a, ab) / length, 0.0, 1.0) : 0.0;
        QPointF const off = q - (a + ab * t);
        best = std::min(best, std::hypot(off.x(), off.y()));
    }
    if (line.size() == 1)
        best = std::hypot(q.x() - line[0].x(), q.y() - line[0].y());
    return best;
}

QVector<QPointF> polyline(Stroke const& line)
{
    QVector<QPointF> points;
    for (StrokePoint const& p : line.path())
        points.push_back(p.pos);
    if (line.closed && points.size() > 2 && points.first() != points.last())
        points.push_back(points.first());
    return points;
}

// Up to so many points of the paint's edge, spread round it.
QVector<QPointF> edgeOf(Fill const& fill)
{
    QVector<QPointF> all;
    for (QPolygonF const& outline : fill.outlines)
        for (QPointF const& q : outline)
            all.push_back(q);
    int const step = std::max(1, int(all.size()) / 160);
    QVector<QPointF> some;
    for (int i = 0; i < all.size(); i += step)
        some.push_back(all[i]);
    return some;
}

bool samePaintBounds(Stroke const& line, Fill const& fill)
{
    QRectF const a = QPolygonF(polyline(line)).boundingRect(), b = fill.bounds();
    return std::abs(a.left() - b.left()) < 3.0 && std::abs(a.top() - b.top()) < 3.0
        && std::abs(a.right() - b.right()) < 3.0 && std::abs(a.bottom() - b.bottom()) < 3.0;
}

bool paintInLines(Fill const& fill)
{
    return fill.link != 0 || fill.follows;
}

} // namespace

QVector<int> Canvas::paintHeldBy(Drawing const& d, QVector<int> const& lines) const
{
    QVector<int> held;
    if (lines.isEmpty())
        return held;
    QVector<QVector<QPointF>> walls;
    QVector<double> slack;
    for (int i : lines) {
        if (i < 0 || i >= d.strokes.size())
            continue;
        walls.push_back(polyline(d.strokes[i]));
        slack.push_back(d.strokes[i].width / 2.0 + gapNow() + 2.0);
    }
    for (int f = 0; f < d.fills.size(); ++f) {
        Fill const& fill = d.fills[f];
        if (!paintInLines(fill) || fill.hidden || fill.locked)
            continue;
        if (fill.link != 0) {
            for (int i : lines)
                if (i >= 0 && i < d.strokes.size() && d.strokes[i].link == fill.link && samePaintBounds(d.strokes[i], fill)) {
                    held.push_back(f);
                    break;
                }
            continue;
        }
        QVector<QPointF> const edge = edgeOf(fill);
        int near = 0;
        for (QPointF const& q : edge)
            for (int w = 0; w < walls.size(); ++w)
                if (distanceToLine(walls[w], q) <= slack[w]) {
                    ++near;
                    break;
                }
        if (!edge.isEmpty() && near >= edge.size() * 0.8)
            held.push_back(f);
    }
    return held;
}

QVector<int> Canvas::linesRound(Drawing const& d, QVector<int> const& fills) const
{
    QVector<int> round;
    for (int f : fills) {
        if (f < 0 || f >= d.fills.size() || !paintInLines(d.fills[f]))
            continue;
        Fill const& fill = d.fills[f];
        QVector<QPointF> const edge = edgeOf(fill);
        for (int i = 0; i < d.strokes.size(); ++i) {
            Stroke const& line = d.strokes[i];
            if (round.contains(i) || line.hidden || line.locked)
                continue;
            if (fill.link != 0) {
                if (line.link == fill.link && samePaintBounds(line, fill))
                    round.push_back(i);
                continue;
            }
            QVector<QPointF> const wall = polyline(line);
            double const slack = line.width / 2.0 + gapNow() + 2.0;
            int near = 0;
            for (QPointF const& q : edge)
                near += distanceToLine(wall, q) <= slack ? 1 : 0;
            if (!edge.isEmpty() && near >= std::max(2.0, edge.size() * 0.15))
                round.push_back(i);
        }
    }
    return round;
}

// A drag of paint alone takes the lines round it (and their other paint) with it.
void Canvas::bringShapesAlong()
{
    if (m_tool != Select || m_selFills.isEmpty())
        return;
    Drawing const view = selectionDrawing();
    QVector<int> strokes = m_selStrokes, fills = m_selFills;
    bool grew = false;
    for (int i : linesRound(view, m_selFills))
        if (!strokes.contains(i)) {
            strokes.push_back(i);
            grew = true;
        }
    if (!grew)
        return;
    for (int f : paintHeldBy(view, strokes))
        if (!fills.contains(f))
            fills.push_back(f);
    setSelection(strokes, fills, m_selPictures);
    m_dragBounds = selectionBounds();
}

DrawingObjects::Ref Canvas::paintLine(Drawing const& drawing, int sheet, Fill const& fill) const
{
    using Ref = DrawingObjects::Ref;
    auto matching = [&](int first, int last, bool foreign) {
        QVector<Ref> refs;
        for (int s = first; s < last; ++s) {
            if (foreign && s == sheet)
                continue;
            auto const& strokes = drawing.strokesOf(s);
            for (int i = 0; i < strokes.size(); ++i)
                if (strokes[i].link == fill.link && samePaintBounds(strokes[i], fill))
                    refs.push_back({s, Ref::StrokeKind, i});
        }
        if (refs.size() > 1) {
            auto withWidth = refs;
            withWidth.removeIf([&](Ref const& ref) { return drawing.strokesOf(ref.sheet)[ref.index].width == 0.0f; });
            if (withWidth.size() == 1)
                return withWidth;
        }
        return refs;
    };
    if (fill.link == 0)
        return {};
    auto const local = matching(sheet, sheet + 1, false);
    if (!local.isEmpty())
        return local.size() == 1 ? local.front() : Ref{};
    auto const foreign = matching(0, Drawing::SheetCount, true);
    return foreign.size() == 1 ? foreign.front() : Ref{};
}

Drawing Canvas::followedSelection(Drawing const& art, QTransform const& transform, bool keepWidth, bool quick) const
{
    Drawing whole = withArt(art);
    Drawing const* const before = realDrawing();
    if (!before || m_tool != Select || transform.isIdentity() || !canEditDrawing())
        return followLines(std::move(whole), before, quick);
    using Ref = DrawingObjects::Ref;
    Layer const& layer = m_document->scene().layers[m_layer];
    QSet<int> fixedJoints[Drawing::SheetCount];
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet)
        for (Stroke const& stroke : before->strokesOf(sheet))
            if (stroke.locked || stroke.hidden)
                for (StrokePoint const& point : stroke.points)
                    if (point.joint != 0)
                        fixedJoints[sheet].insert(point.joint);
    auto movable = [&](Ref const& ref) {
        if (!layer.sheetShown(ref.sheet) || !DrawingObjects::pickable(*before, ref))
            return false;
        if (ref.kind == Ref::StrokeKind)
            for (StrokePoint const& point : before->strokesOf(ref.sheet)[ref.index].points)
                if (fixedJoints[ref.sheet].contains(point.joint))
                    return false;
        return true;
    };
    auto add = [](QVector<Ref>& refs, Ref const& ref) {
        if (!refs.contains(ref))
            refs.push_back(ref);
    };
    QVector<Ref> const selected = selectedObjects();
    QVector<Ref> lines, carried;
    for (Ref const& ref : selected)
        if (ref.kind == Ref::StrokeKind)
            lines.push_back(ref);

    struct Wall { Ref ref; QVector<QPointF> path; QRectF reach; double slack; };
    QVector<Wall> walls;
    auto wallsFor = [&](int sheet, QRectF const& bounds) {
        QVector<int> result;
        for (int s : {sheet, int(Drawing::LineSheet)}) {
            for (int i = 0; i < before->strokesOf(s).size(); ++i) {
                Stroke const& line = before->strokesOf(s)[i];
                double const slack = line.width / 2.0 + gapNow() + 2.0;
                QRectF const reach = line.bounds().adjusted(-slack, -slack, slack, slack);
                if (!reach.intersects(bounds))
                    continue;
                Ref const ref{s, Ref::StrokeKind, i};
                auto const cached = std::find_if(walls.cbegin(), walls.cend(), [&](Wall const& w) { return w.ref == ref; });
                int const index = int(cached - walls.cbegin());
                if (cached == walls.cend())
                    walls.push_back({ref, polyline(line), reach, slack});
                if (!result.contains(index))
                    result.push_back(index);
            }
            if (sheet == Drawing::LineSheet)
                break;
        }
        return result;
    };
    auto samples = [](Fill const& fill) {
        QVector<QPointF> points;
        double total = 0.0;
        for (QPolygonF const& edge : fill.outlines)
            for (int n = 0; n < edge.size(); ++n)
                total += QLineF(edge[n], edge[(n + 1) % edge.size()]).length();
        double const step = std::max(2.0, total / 160.0);
        for (QPolygonF const& edge : fill.outlines)
            for (int n = 0; n < edge.size(); ++n) {
                QPointF const a = edge[n], b = edge[(n + 1) % edge.size()];
                int const count = int(std::ceil(QLineF(a, b).length() / step));
                for (int k = 0; k < count; ++k)
                    points.push_back(a + (b - a) * ((k + 0.5) / count));
            }
        return points;
    };
    auto covering = [&](int sheet, Fill const& fill) {
        QVector<int> const options = wallsFor(sheet, fill.bounds());
        QVector<QPointF> const edge = samples(fill);
        QVector<int> hits(options.size(), 0);
        int covered = 0, local = 0;
        for (QPointF const& at : edge) {
            bool here = false, onSheet = false;
            for (int j = 0; j < options.size(); ++j) {
                Wall const& w = walls[options[j]];
                if (!w.reach.contains(at) || distanceToLine(w.path, at) > w.slack)
                    continue;
                ++hits[j];
                here = true;
                onSheet = onSheet || w.ref.sheet == sheet;
            }
            covered += here;
            local += onSheet;
        }
        QVector<Ref> result;
        if (!edge.isEmpty() && covered >= edge.size() * 0.8)
            for (int j = 0; j < options.size(); ++j) {
                Ref const& ref = walls[options[j]].ref;
                if (hits[j] >= std::max(2.0, edge.size() * 0.1) && (local < edge.size() * 0.8 || ref.sheet == sheet))
                    result.push_back(ref);
            }
        return result;
    };

    for (Ref const& ref : selected) {
        if (ref.kind != Ref::FillKind)
            continue;
        Fill const& fill = before->fillsOf(ref.sheet)[ref.index];
        if (!paintInLines(fill))
            continue;
        QVector<Ref> const owners = fill.link != 0 ? QVector<Ref>{paintLine(*before, ref.sheet, fill)} : covering(ref.sheet, fill);
        if (std::any_of(owners.cbegin(), owners.cend(), [&](Ref const& owner) { return owner.index < 0 || !movable(owner); }))
            continue;
        if (std::any_of(owners.cbegin(), owners.cend(), [&](Ref const& owner) { return owner.sheet != ref.sheet; })) {
            for (Ref const& owner : owners)
                add(lines, owner);
            add(carried, ref);
        }
    }

    for (int sheet = 0; sheet < Drawing::SheetCount && !lines.isEmpty(); ++sheet) {
        if (!layer.sheetShown(sheet))
            continue;
        auto const& fills = before->fillsOf(sheet);
        for (int i = 0; i < fills.size(); ++i) {
            Ref const ref{sheet, Ref::FillKind, i};
            Fill const& fill = fills[i];
            if (!paintInLines(fill) || !movable(ref) || carried.contains(ref))
                continue;
            if (fill.link != 0) {
                Ref const owner = paintLine(*before, sheet, fill);
                if (owner.index >= 0 && (owner.sheet != sheet || selected.contains(ref)) && movable(owner) && lines.contains(owner))
                    add(carried, ref);
                continue;
            }
            bool const foreign = std::any_of(lines.cbegin(), lines.cend(), [sheet](Ref const& ref) { return ref.sheet == Drawing::LineSheet && sheet != ref.sheet; });
            if (foreign) {
                auto const owners = covering(sheet, fill);
                if (!owners.isEmpty() && std::all_of(owners.cbegin(), owners.cend(), [&](Ref const& owner) { return lines.contains(owner) && movable(owner); }))
                    add(carried, ref);
            }
        }
    }
    for (Ref const& ref : lines)
        if (!selected.contains(ref)) {
            Stroke& stroke = whole.strokesOf(ref.sheet)[ref.index];
            float const width = stroke.width;
            stroke.transform(transform);
            if (keepWidth)
                stroke.width = width;
        }
    for (Ref const& ref : carried)
        if (!selected.contains(ref))
            whole.fillsOf(ref.sheet)[ref.index].transform(transform);
    return followLines(std::move(whole), before, quick, carried, &layer);
}

// What a moved or scaled selection snaps to: the other shown art, and the layer's centre.
QVector<QRectF> Canvas::alignTargets() const
{
    QVector<QRectF> targets{QRectF(0.0, 0.0, 0.0, 0.0)};
    Drawing const* const d = currentDrawing();
    if (!d)
        return targets;
    for (int i = 0; i < d->strokes.size(); ++i)
        if (!m_selStrokes.contains(i) && !d->strokes[i].hidden)
            targets.push_back(d->strokes[i].bounds());
    for (int i = 0; i < d->fills.size(); ++i)
        if (!m_selFills.contains(i) && !d->fills[i].hidden)
            targets.push_back(d->fills[i].bounds());
    return targets;
}

QPointF Canvas::aligned(QPointF by, bool gridded)
{
    m_alignLines.clear();
    QRectF const box = m_dragBounds.translated(by);
    if (!aligns() || !currentDrawing())
        return gridded ? by + QPointF(onMoveGrid(box.left()) - box.left(), onMoveGrid(box.top()) - box.top()) : by;
    double const near = 6.0 / std::max(m_zoom, 1e-6);
    double bestX = near, bestY = near, moveX = 0.0, moveY = 0.0;
    QRectF withX, withY;
    bool foundX = false, foundY = false;
    double atX = 0.0, atY = 0.0;
    auto look = [&](QRectF const& other) {
        double const mineX[3] = {box.left(), box.center().x(), box.right()}, theirsX[3] = {other.left(), other.center().x(), other.right()};
        double const mineY[3] = {box.top(), box.center().y(), box.bottom()}, theirsY[3] = {other.top(), other.center().y(), other.bottom()};
        for (int i = 0; i < 3; ++i) {
            for (int k = 0; k < 3; ++k) {
                if (std::abs(theirsX[k] - mineX[i]) < bestX) {
                    bestX = std::abs(theirsX[k] - mineX[i]);
                    moveX = theirsX[k] - mineX[i];
                    atX = theirsX[k];
                    withX = other;
                    foundX = true;
                }
                if (std::abs(theirsY[k] - mineY[i]) < bestY) {
                    bestY = std::abs(theirsY[k] - mineY[i]);
                    moveY = theirsY[k] - mineY[i];
                    atY = theirsY[k];
                    withY = other;
                    foundY = true;
                }
            }
        }
    };
    for (QRectF const& other : alignTargets())
        look(other);
    // Not in line with anything that way: the top left corner goes onto the move grid.
    if (gridded && !foundX)
        moveX = onMoveGrid(box.left()) - box.left();
    if (gridded && !foundY)
        moveY = onMoveGrid(box.top()) - box.top();
    QRectF const moved = box.translated(moveX, moveY);
    if (foundX)
        m_alignLines.push_back(QLineF(atX, std::min(moved.top(), withX.top()), atX, std::max(moved.bottom(), withX.bottom())));
    if (foundY)
        m_alignLines.push_back(QLineF(std::min(moved.left(), withY.left()), atY, std::max(moved.right(), withY.right()), atY));
    return by + QPointF(moveX, moveY);
}

QPointF Canvas::alignedCorner(QPointF corner, bool gridded)
{
    m_alignLines.clear();
    if (!aligns() || !currentDrawing())
        return gridded ? QPointF(onMoveGrid(corner.x()), onMoveGrid(corner.y())) : corner;
    double const near = 6.0 / std::max(m_zoom, 1e-6);
    double bestX = near, bestY = near;
    QPointF to = corner;
    QRectF withX, withY;
    bool foundX = false, foundY = false;
    auto look = [&](QRectF const& other) {
        double const theirsX[3] = {other.left(), other.center().x(), other.right()};
        double const theirsY[3] = {other.top(), other.center().y(), other.bottom()};
        for (int k = 0; k < 3; ++k) {
            if (std::abs(theirsX[k] - corner.x()) < bestX) {
                bestX = std::abs(theirsX[k] - corner.x());
                to.setX(theirsX[k]);
                withX = other;
                foundX = true;
            }
            if (std::abs(theirsY[k] - corner.y()) < bestY) {
                bestY = std::abs(theirsY[k] - corner.y());
                to.setY(theirsY[k]);
                withY = other;
                foundY = true;
            }
        }
    };
    for (QRectF const& other : alignTargets())
        look(other);
    if (gridded && !foundX)
        to.setX(onMoveGrid(corner.x()));
    if (gridded && !foundY)
        to.setY(onMoveGrid(corner.y()));
    if (foundX)
        m_alignLines.push_back(QLineF(to.x(), std::min(to.y(), withX.top()), to.x(), std::max(to.y(), withX.bottom())));
    if (foundY)
        m_alignLines.push_back(QLineF(std::min(to.x(), withY.left()), to.y(), std::max(to.x(), withY.right()), to.y()));
    return to;
}

// Adds every line and painted area of that colour to the lists.
static void sameColour(Drawing const& d, int swatch, QColor const& colour, QVector<int>& strokes, QVector<int>& fills)
{
    for (int i = 0; i < d.strokes.size(); ++i)
        if (d.strokes[i].swatch == swatch && d.strokes[i].color == colour && !strokes.contains(i))
            strokes.push_back(i);
    for (int i = 0; i < d.fills.size(); ++i)
        if (d.fills[i].swatch == swatch && d.fills[i].color == colour && !fills.contains(i))
            fills.push_back(i);
}

bool Canvas::selectAt(QPointF p, bool toggle)
{
    Drawing const view = selectionDrawing();
    Drawing const* const d = &view;
    QVector<int> strokes = toggle ? m_selStrokes : QVector<int>();
    QVector<int> fills = toggle ? m_selFills : QVector<int>();
    QVector<int> pictures = toggle ? m_selPictures : QVector<int>();
    auto flip = [](QVector<int>& list, int i) {
        if (list.contains(i))
            list.removeAll(i);
        else
            list.push_back(i);
    };
    if (d) {
        // Lines are on top of paint, and later items on top of earlier ones.
        double const reach = 4.0 / m_zoom;
        for (int i = int(d->strokes.size()) - 1; i >= 0; --i) {
            if (!d->strokes[i].hidden && !d->strokes[i].locked && d->strokes[i].hit(p, reach)) {
                if (m_selectByColour) {
                    sameColour(*d, d->strokes[i].swatch, d->strokes[i].color, strokes, fills);
                    setSelection(strokes, fills);
                    return true;
                }
                flip(strokes, i);
                // The paint made inside the line goes with it (paint alone can still be clicked).
                bool const taken = strokes.contains(i);
                for (int f : paintHeldBy(*d, {i}))
                    if (taken && !fills.contains(f))
                        fills.push_back(f);
                    else if (!taken)
                        fills.removeAll(f);
                setSelection(strokes, fills, pictures);
                return true;
            }
        }
        for (int i = int(d->fills.size()) - 1; i >= 0; --i) {
            if (!d->fills[i].hidden && !d->fills[i].locked && d->fills[i].contains(p)) {
                if (m_selectByColour) {
                    sameColour(*d, d->fills[i].swatch, d->fills[i].color, strokes, fills);
                    setSelection(strokes, fills);
                    return true;
                }
                // Shift on paint its selected line already brought along keeps it (as it was before lines took their paint).
                if (!(toggle && fills.contains(i) && paintHeldBy(*d, strokes).contains(i)))
                    flip(fills, i);
                setSelection(strokes, fills, pictures);
                return true;
            }
        }
        // A picture, under the lines and the paint: pressed anywhere on it.  (They are picked on the line art, which they lie with.)
        for (int i = picturesHere() ? int(d->pictures.size()) - 1 : -1; i >= 0; --i) {
            Picture const& picture = d->pictures[i];
            if (picture.hidden || picture.locked || !picture.placement.isInvertible() || !QRectF(QPointF(0, 0), QSizeF(picture.size)).contains(picture.placement.inverted().map(p)))
                continue;
            flip(pictures, i);
            setSelection(strokes, fills, pictures);
            return true;
        }
    }
    if (!toggle)
        setSelection({}, {});
    return false;
}

void Canvas::selectInRect(QRectF const& rect, bool add)
{
    selectInside([&rect](QPointF q) { return rect.contains(q); }, add);
}

void Canvas::selectInside(std::function<bool(QPointF)> const& within, bool add)
{
    Drawing const view = selectionDrawing();
    Drawing const* const d = &view;
    QVector<int> strokes = add ? m_selStrokes : QVector<int>();
    QVector<int> fills = add ? m_selFills : QVector<int>();
    QVector<int> pictures = add ? m_selPictures : QVector<int>();
    if (d) {
        // A picture is taken when all of it is inside the shape.
        for (int i = 0; picturesHere() && i < d->pictures.size(); ++i) {
            if (pictures.contains(i) || d->pictures[i].hidden || d->pictures[i].locked)
                continue;
            QPolygonF const corners = d->pictures[i].placement.map(QPolygonF(QRectF(QPointF(0, 0), QSizeF(d->pictures[i].size))));
            bool inside = !corners.isEmpty();
            for (QPointF const& corner : corners)
                inside = inside && within(corner);
            if (inside)
                pictures.push_back(i);
        }
        // An item is taken when any of its points is inside the shape.
        for (int i = 0; i < d->strokes.size(); ++i) {
            if (strokes.contains(i) || d->strokes[i].hidden || d->strokes[i].locked)
                continue;
            for (StrokePoint const& sp : d->strokes[i].points) {
                if (within(sp.pos)) {
                    strokes.push_back(i);
                    break;
                }
            }
        }
        for (int i = 0; i < d->fills.size(); ++i) {
            if (fills.contains(i) || d->fills[i].hidden || d->fills[i].locked)
                continue;
            bool inside = false;
            for (QPolygonF const& outline : d->fills[i].outlines)
                for (QPointF const& q : outline)
                    inside = inside || within(q);
            if (inside)
                fills.push_back(i);
        }
    }
    setSelection(strokes, fills, pictures);
}

void Canvas::onActionSelectWithCurrentColour()
{
    Drawing const* const d = currentDrawing();
    if (!d)
        return;
    if (!selecting())
        setTool(Select);
    QColor const colour = m_document->scene().resolve(m_swatch, Qt::black);
    auto matches = [&](int swatch, QColor const& own) {
        return m_swatch != Scene::kNoSwatch ? swatch == m_swatch : (swatch == Scene::kNoSwatch && own == colour);
    };
    QVector<int> strokes, fills;
    for (int i = 0; i < d->strokes.size(); ++i)
        if (matches(d->strokes[i].swatch, d->strokes[i].color))
            strokes.push_back(i);
    for (int i = 0; i < d->fills.size(); ++i)
        if (matches(d->fills[i].swatch, d->fills[i].color))
            fills.push_back(i);
    setSelection(strokes, fills);
}

void Canvas::onActionSelectWithCurrentTexture()
{
    Drawing const* const d = currentDrawing();
    if (!d)
        return;
    int const texture = m_lineTexture;      // (taking up the Select tool does not change it)
    if (!selecting())
        setTool(Select);
    QVector<int> strokes;
    for (int i = 0; i < d->strokes.size(); ++i)
        if (d->strokes[i].texture == texture && d->strokes[i].width > 0.0f)
            strokes.push_back(i);
    setSelection(strokes, {});
}

void Canvas::onActionInvertSelection()
{
    Drawing const* const d = currentDrawing();
    if (!d || !selecting())
        return;
    QVector<int> strokes, fills;
    for (int i = 0; i < d->strokes.size(); ++i)
        if (!m_selStrokes.contains(i))
            strokes.push_back(i);
    for (int i = 0; i < d->fills.size(); ++i)
        if (!m_selFills.contains(i))
            fills.push_back(i);
    QVector<int> pictures;
    for (int i = 0; i < d->pictures.size(); ++i)
        if (pictureHere(d->pictures[i]) && !m_selPictures.contains(i))
            pictures.push_back(i);
    setSelection(strokes, fills, pictures);
}
