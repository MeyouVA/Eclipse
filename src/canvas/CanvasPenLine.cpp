// Eclipse - the Camera view: the pen's line as it is drawn - its corners found, its tremble smoothed, its taper and speed shown.
#include "canvas/Canvas.h"

#include <QLineF>

#include <algorithm>
#include <cmath>

#include "canvas/CanvasPencilLinesShared.h"

using namespace canvas_pencil_lines_shared;

namespace {

constexpr double kDegrees = 180.0 / 3.14159265358979323846;

// Where the line is, so far along it.
QPointF placeAt(QVector<StrokePoint> const& points, QVector<double> const& along, double at)
{
    int const k = std::clamp(int(std::lower_bound(along.begin(), along.end(), at) - along.begin()), 1, int(along.size()) - 1);
    double const span = along[k] - along[k - 1];
    double const t = span > 1e-12 ? std::clamp((at - along[k - 1]) / span, 0.0, 1.0) : 0.0;
    return points[k - 1].pos + (points[k].pos - points[k - 1].pos) * t;
}

// How far the line turns at a sample, in degrees, seen from so far before it to so far after it.
double turnAt(QVector<StrokePoint> const& points, QVector<double> const& along, int i, double reach)
{
    QPointF const in = points[i].pos - placeAt(points, along, std::max(along[i] - reach, 0.0));
    QPointF const out = placeAt(points, along, std::min(along[i] + reach, along.last())) - points[i].pos;
    return std::atan2(in.x() * out.y() - in.y() * out.x(), in.x() * out.x() + in.y() * out.y()) * kDegrees;
}

}  // namespace

void Canvas::markCorners(QVector<StrokePoint>& points, double degrees, double pixel)
{
    int const n = int(points.size());
    for (StrokePoint& point : points)
        point.corner = false;
    if (n < 3 || degrees >= 180.0)
        return;
    QVector<double> const along = distancesAlong(points);
    // A corner turns as much close by as from further away; a bend only from further away, a tremble only close by.
    double const near = 3.0 * pixel, wide = 8.0 * pixel;
    int best = -1;
    double most = 0.0;
    for (int i = 1; i + 1 < n; ++i) {
        if (best >= 0 && along[i] - along[best] > wide) {
            points[best].corner = true;
            best = -1;
            most = 0.0;
        }
        if (along[i] < near || along.last() - along[i] < near)
            continue;
        double const close = turnAt(points, along, i, near), far = turnAt(points, along, i, wide);
        if (std::abs(close) < degrees || std::abs(far) < degrees || close * far < 0.0)
            continue;
        // Samples far apart: when those on both sides turn the same way too, it is a bend drawn fast.
        if (i > 1 && i + 2 < n && along[i] - along[i - 1] > near && along[i + 1] - along[i] > near) {
            double const before = turnAt(points, along, i - 1, near), after = turnAt(points, along, i + 1, near);
            if (before / close > 0.4 && after / close > 0.4)
                continue;
        }
        double const turn = std::abs(close) + std::abs(far);
        if (turn > most) {
            most = turn;
            best = i;
        }
    }
    if (best >= 0)
        points[best].corner = true;
}

void Canvas::smoothSamples(QVector<StrokePoint>& points, double least)
{
    int const n = int(points.size());
    if (n < 4 || least <= 0.0)
        return;
    QVector<StrokePoint> const was = points;
    QVector<double> const along = distancesAlong(was);
    for (int from = 0, to = 0; from + 1 < n; from = to) {
        to = from + 1;
        while (to + 1 < n && !was[to].corner)
            ++to;
        // Each sample goes to where the bend that best follows those round it is; a corner stays where it was put.
        for (int i = was[from].corner ? from + 1 : from; i <= to; ++i) {
            if (i == to && was[to].corner)
                break;
            double const gap = (along[std::min(i + 1, to)] - along[std::max(i - 1, from)]) / (i > from && i < to ? 2.0 : 1.0);
            // (Samples far apart: wide enough to take in those beside it.)
            double const spread = std::max(least, gap * 0.8);
            double m0 = 0, m1 = 0, m2 = 0, m3 = 0, m4 = 0, pressure = 0, opacity = 0;
            QPointF v0, v1, v2;
            auto add = [&](int k) {
                double const t = (along[k] - along[i]) / spread;
                double const share = (along[std::min(k + 1, to)] - along[std::max(k - 1, from)]) / spread * std::exp(-t * t / 2.0);
                m0 += share;
                m1 += share * t;
                m2 += share * t * t;
                m3 += share * t * t * t;
                m4 += share * t * t * t * t;
                QPointF const off = (was[k].pos - was[i].pos) * share;
                v0 += off;
                v1 += off * t;
                v2 += off * t * t;
                pressure += was[k].pressure * share;
                opacity += was[k].opacity * share;
            };
            add(i);
            for (int k = i - 1; k >= from && along[i] - along[k] <= spread * 3.0; --k)
                add(k);
            for (int k = i + 1; k <= to && along[k] - along[i] <= spread * 3.0; ++k)
                add(k);
            double const a = m2 * m4 - m3 * m3, b = m2 * m3 - m1 * m4, c = m1 * m3 - m2 * m2;
            double const whole = m0 * a + m1 * b + m2 * c;
            if (m0 <= 1e-12 || whole <= 1e-7 * m0 * m0 * m0)
                continue;       // too few to say more than it does itself
            points[i].pos = was[i].pos + (v0 * a + v1 * b + v2 * c) / whole;
            if (i > from && i < to) {
                points[i].pressure = float(pressure / m0);
                points[i].opacity = float(opacity / m0);
            }
        }
    }
}

void Canvas::easeThickness(QVector<StrokePoint>& points, double width)
{
    // A tip is at least as long as the line is thick: a light first touch makes a point, not a slanted cut.
    if (width <= 0.0)
        return;
    auto ease = [&](int i, int beside) {
        double const far = QLineF(points[i].pos, points[beside].pos).length();
        points[i].pressure = std::max(points[i].pressure, float(points[beside].pressure - far / width));
    };
    for (int i = int(points.size()) - 2; i >= 0; --i)
        ease(i, i + 1);
    for (int i = 1; i < points.size(); ++i)
        ease(i, i - 1);
}

void Canvas::settlePenLine(Stroke& line) const
{
    double const pixel = 1.0 / std::max(m_zoom, 1e-6);
    markCorners(line.points, m_cornerAngle, pixel);
    smoothSamples(line.points, smoothingFor(meanPressure()) * 0.2 * pixel);
    if (m_tool == Brush)
        easeThickness(line.points, line.width);
}

double Canvas::penTolerance() const
{
    // In pixels.  A quick line is followed less strictly, or each of its few samples shows as a bend.
    // (Not with much Smoothing: that has evened the samples out already.)
    int const smoothing = smoothingFor(meanPressure());
    return 0.2 + smoothing * 0.01 + std::clamp(50 - smoothing, 0, std::min(smoothing, 25)) * 0.028 * penHaste();
}

double Canvas::penHaste() const
{
    int const n = int(m_stroke.points.size());
    if (n < 3)
        return 0.0;
    // (It fades out as a line gets long: that is too much to work out again at every move.)
    double const fade = std::clamp((kQuickSamples - n) / 100.0, 0.0, 1.0);
    return fade * std::clamp((distancesAlong(m_stroke.points).last() * m_zoom / (n - 1) - 6.0) / 12.0, 0.0, 1.0);
}

double Canvas::meanPressure() const
{
    if (m_rawPressure.isEmpty())
        return 1.0;
    double sum = 0.0;
    for (float p : m_rawPressure)
        sum += p;
    return sum / m_rawPressure.size();
}

Stroke Canvas::penLineNow() const
{
    Stroke line = m_stroke;
    bool const pen = m_tool == Brush || (m_tool == Pencil && m_pencilMode == PencilDraw);
    if (!pen || line.points.size() < 2)
        return line;
    settlePenLine(line);
    if (m_tool == Brush) {
        // (The end's taper comes when the pen lifts: until then there is no end.)
        LineOptions options = m_lineOptions;
        options.endTaper = 0;
        applyTaperAndSpeed(line, options, m_zoom);
    }
    int const count = int(line.points.size());
    if (smoothingFor(meanPressure()) >= kFitFrom && penHaste() > 0.0) {
        // A quick line: few samples, so the curve it will be kept as is worked out at once.
        QVector<StrokePoint> const drawn = evenlySampled(line.points, 2.0 / std::max(m_zoom, 1e-6));
        for (StrokePoint& point : line.points)
            point.pressure = 1.0f;
        line.fitDrawn(penTolerance() / std::max(m_zoom, 1e-6));
        line.takeThicknessFrom(drawn);
        return line;
    }
    line.curve = count <= 600;      // (a long one in straight bits, to keep up with the pen)
    return line;
}
