// Eclipse - painted areas: contours, pieces, overlaps, cut and kept within areas, merged.
#include "model/scene/Scene.h"
#include "model/geometry/Morph.h"

#include <QHash>
#include <QPainterPath>
#include <QSet>

#include <QLineF>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include "model/scene/FillShared.h"

using namespace fill_shared;

namespace {

bool keepContourWithinOutline(Stroke& fitted, QPolygonF const& outline, int start, double tolerance)
{
    int const count = int(outline.size());
    int const spans = int(fitted.points.size());
    auto original = [&](int at) { return outline[(start + at + count) % count]; };
    QVector<int> source;
    source.reserve(spans + 1);
    int next = 0;
    for (StrokePoint const& point : std::as_const(fitted.points)) {
        while (next < count && original(next) != point.pos)
            ++next;
        if (next == count)
            return false;
        source.push_back(next++);
    }
    source.push_back(count);

    // Only a long gap in the source can leave a fitted span without enough points to constrain it.
    double const reach = std::max(tolerance, 1e-4) + 1e-6;
    QVector<double> lengths;
    lengths.reserve(count);
    for (int i = 0; i < count; ++i)
        lengths.push_back(QLineF(original(i), original(i + 1)).length());
    auto sparseEdge = [&](int index) {
        int const edge = (index + count) % count;
        double const nearby = std::max(lengths[(edge + count - 1) % count], lengths[(edge + 1) % count]);
        return lengths[edge] > std::max(16.0 * reach, 4.0 * nearby);
    };
    QVector<bool> checkSpan(spans, false);
    for (int i = 0; i < spans; ++i)
        for (int edge = source[i] - 1; edge <= source[i + 1] && !checkSpan[i]; ++edge)
            checkSpan[i] = sparseEdge(edge);
    QVector<bool> straighten(spans, false);
    QVector<int> segmentOf;
    QVector<StrokePoint> const samples = fitted.path(&segmentOf);
    for (int i = 0; i < samples.size(); ++i) {
        int const span = segmentOf[i];
        if (straighten[span])
            continue;
        // (Elsewhere only a curve that strays well off: one that runs past a tip, or bulges between two far samples.)
        double const allowed = checkSpan[span] ? reach : reach * 3.0;
        bool withinLimit = false;
        for (int j = source[span]; j < source[span + 1] && !withinLimit; ++j)
            withinLimit = distanceToSegment(samples[i].pos, original(j), original(j + 1)) <= allowed;
        straighten[span] = !withinLimit;
    }
    if (!straighten.contains(true))
        return true;

    // Keep the good curves and rebuild only inaccurate spans from their exact source edges.
    QVector<StrokePoint> points;
    points.reserve(count);
    for (int i = 0; i < spans; ++i) {
        StrokePoint point = fitted.points[i];
        if (straighten[(i + spans - 1) % spans]) {
            point.in = (original(source[i] - 1) - point.pos) / 3.0;
            point.corner = true;
        }
        if (straighten[i]) {
            point.out = (original(source[i] + 1) - point.pos) / 3.0;
            point.corner = true;
        }
        points.push_back(point);
        if (straighten[i])
            for (int j = source[i] + 1; j < source[i + 1]; ++j) {
                QPointF const p = original(j);
                points.push_back({p, 1.0f, true, true, (original(j - 1) - p) / 3.0, (original(j + 1) - p) / 3.0});
            }
    }
    fitted.points = std::move(points);
    return true;
}

}  // namespace

Stroke Fill::contourOf(QPolygonF const& polygon, double tolerance)
{
    Stroke contour;
    contour.closed = true;
    QPolygonF ring = polygon;
    if (ring.size() > 1 && ring.first() == ring.last())
        ring.removeLast();
    for (QPointF const& p : std::as_const(ring))
        contour.points.push_back({p, 1.0f});
    if (ring.size() < 4 || tolerance < 0)
        return contour;     // a triangle: its three corners; or the outline wanted just as it is
    int start = 0;
    double sharpest = 2.0;
    int const count = int(ring.size());
    for (int i = 0; i < count; ++i) {
        QPointF const in = ring[i] - ring[(i + count - 1) % count], out = ring[(i + 1) % count] - ring[i];
        double const lengths = std::hypot(in.x(), in.y()) * std::hypot(out.x(), out.y());
        double const cosine = lengths > 0 ? (in.x() * out.x() + in.y() * out.y()) / lengths : 1.0;
        if (cosine < sharpest) {
            sharpest = cosine;
            start = i;
        }
    }
    Stroke open;
    for (int i = 0; i <= count; ++i)
        open.points.push_back({ring[(start + i) % count], 1.0f});
    open.fit(tolerance, 55.0);
    if (!open.curve || open.points.size() < 3)
        return contour;
    // Round to where it began: the last point is the first again, and gives it its handle.
    StrokePoint last = open.points.takeLast();
    StrokePoint& first = open.points.first();
    first.handles = true;
    first.in = last.in;
    double const inLength = std::hypot(first.in.x(), first.in.y()), outLength = std::hypot(first.out.x(), first.out.y());
    bool const turnsThere = sharpest < std::cos(55.0 * 3.14159265358979323846 / 180.0);
    if (turnsThere) {
        first.corner = true;
    } else if (inLength > 1e-9 && outLength > 1e-9) {
        // A smooth stretch: the two handles are put in line, so that no kink is left where the curve closes.
        QPointF direction = first.out / outLength - first.in / inLength;
        double const length = std::hypot(direction.x(), direction.y());
        if (length > 1e-9) {
            direction /= length;
            first.out = direction * outLength;
            first.in = -direction * inLength;
        }
    }
    open.closed = true;
    if (!keepContourWithinOutline(open, ring, start, tolerance))
        return contour;
    return open;
}

Fill Fill::fromStroke(Stroke const& stroke, double tolerance)
{
    Fill shape;
    shape.swatch = stroke.swatch;
    shape.color = stroke.color;
    shape.order = stroke.order;
    shape.group = stroke.group;
    shape.gradPlaced = stroke.gradPlaced;
    shape.gradFrom = stroke.gradFrom;
    shape.gradTo = stroke.gradTo;
    shape.texture = stroke.texture;
    shape.textureAmount = stroke.textureAmount;
    shape.textureCrisp = stroke.textureCrisp;
    shape.textureLow = stroke.textureLow;
    shape.textureHigh = stroke.textureHigh;
    for (QPolygonF const& polygon : stroke.outlinePolygons()) {
        Stroke contour = contourOf(polygon, tolerance);
        if (contour.points.size() == 2 && contour.path().size() < 4) {
            // Keep the raw painted outline if the fitted loop is only two points and its closing sample.
            contour = contourOf(polygon, -1.0);
            contour.curve = true;
            for (StrokePoint& point : contour.points)
                point.corner = true;
        }
        contour.sourceIdentity = stroke.sourceIdentity;
        shape.contours.push_back(contour);
    }
    shape.rebuild();
    return shape;
}

QVector<Fill> Fill::pieces(QVector<int> const& counts) const
{
    Fill blank = *this;
    blank.outlines.clear();
    blank.contours.clear();
    blank.text.clear();
    blank.textFont.clear();
    blank.textAt = QPointF();
    blank.textShape = QTransform();
    bool const curves = contours.size() == outlines.size();
    QVector<Fill> made;
    auto put = [&](Fill& piece, int outline) {
        piece.outlines.push_back(outlines[outline]);
        if (curves)
            piece.contours.push_back(contours[outline]);
    };
    int total = 0;
    bool sound = !counts.isEmpty();
    for (int count : counts) {
        sound = sound && count > 0;
        total += count;
    }
    if (sound && total == outlines.size()) {
        int next = 0;
        for (int count : counts) {
            Fill piece = blank;
            for (int k = 0; k < count; ++k)
                put(piece, next++);
            made.push_back(piece);
        }
        return made;
    }
    QVector<int> depth(outlines.size(), 0);
    for (int i = 0; i < outlines.size(); ++i)
        for (int j = 0; j < outlines.size(); ++j)
            if (i != j && !outlines[i].isEmpty() && outlines[j].containsPoint(outlines[i].first(), Qt::OddEvenFill))
                ++depth[i];
    QVector<int> pieceOf(outlines.size(), -1);
    for (int i = 0; i < outlines.size(); ++i) {
        if (depth[i] % 2 != 0)
            continue;
        pieceOf[i] = int(made.size());
        made.push_back(blank);
        put(made.last(), i);
    }
    for (int i = 0; i < outlines.size(); ++i) {
        if (depth[i] % 2 == 0)
            continue;
        int round = -1;
        double least = 0.0;
        for (int j = 0; j < outlines.size(); ++j) {
            if (pieceOf[j] < 0 || !outlines[j].containsPoint(outlines[i].first(), Qt::OddEvenFill))
                continue;
            QRectF const box = outlines[j].boundingRect();
            double const size = box.width() * box.height();
            if (round < 0 || size < least) {
                round = j;
                least = size;
            }
        }
        if (round >= 0)
            put(made[pieceOf[round]], i);
    }
    return made;
}

bool Fill::overlaps(Fill const& other) const
{
    if (!bounds().intersects(other.bounds()))
        return false;
    QPainterPath const common = pathOfOutlines(outlines).intersected(pathOfOutlines(other.outlines));
    double area = 0.0;
    for (QPolygonF const& polygon : common.toSubpathPolygons())
        area += areaOfPolygon(polygon);
    return area > 0.01;
}

QVector<Fill> Fill::minus(QVector<QPolygonF> const& area, double tolerance, bool* changed) const
{
    if (changed)
        *changed = false;
    QPainterPath const cut = pathOfOutlines(area);
    if (outlines.isEmpty() || !bounds().intersects(cut.boundingRect()))
        return {*this};
    QPainterPath const mine = pathOfOutlines(outlines);
    QPainterPath const taken = mine.intersected(cut);
    double lost = 0.0;
    for (QPolygonF const& polygon : taken.toSubpathPolygons())
        lost += areaOfPolygon(polygon);
    if (lost < 0.01)
        return {*this};     // the cut passes it by
    if (changed)
        *changed = true;
    return areasOf(mine.subtracted(cut), *this, {this}, tolerance);
}

QVector<Fill> Fill::within(QVector<QPolygonF> const& area, double tolerance) const
{
    QPainterPath const cut = pathOfOutlines(area);
    if (outlines.isEmpty() || !bounds().intersects(cut.boundingRect()))
        return {};
    QPainterPath const taken = pathOfOutlines(outlines).intersected(cut);
    double kept = 0.0;
    for (QPolygonF const& polygon : taken.toSubpathPolygons())
        kept += areaOfPolygon(polygon);
    if (kept < 0.01)
        return {};
    return areasOf(taken, *this, {this}, tolerance);
}

bool Fill::mergeWith(Fill const& other, double tolerance)
{
    if (!overlaps(other))
        return false;
    QVector<Fill> const joined = areasOf(pathOfOutlines(outlines).united(pathOfOutlines(other.outlines)), *this, {this, &other}, tolerance);
    if (joined.isEmpty())
        return false;
    Fill all = joined.first();
    for (int k = 1; k < joined.size(); ++k) {
        if (all.contours.isEmpty())
            for (QPolygonF const& outline : std::as_const(all.outlines))
                all.contours.push_back(contourOf(outline, tolerance));
        if (joined[k].contours.isEmpty())
            for (QPolygonF const& outline : joined[k].outlines)
                all.contours.push_back(contourOf(outline, tolerance));
        else
            all.contours += joined[k].contours;
        all.rebuild();
    }
    *this = all;
    return true;
}
