// Eclipse - the look of the Node View's canvas: its field of dots, and the face of a node.
#pragma once

#include <QLinearGradient>
#include <QPainter>
#include <QVector>

#include <cmath>

namespace NodeCanvas {

// Dots that move and grow with the graph, every fourth one brighter; thinned out as it gets smaller.
inline void drawDots(QPainter& p, QSize size, QPointF pan, double zoom, QColor const& ground)
{
    double step = 24.0 * zoom;
    if (!(step > 0.0))
        return;
    while (step < 16.0)
        step *= 2.0;
    int const firstColumn = int(std::floor(-pan.x() / step)), firstRow = int(std::floor(-pan.y() / step));
    int const lastColumn = int(std::ceil((size.width() - pan.x()) / step)), lastRow = int(std::ceil((size.height() - pan.y()) / step));
    QVector<QPointF> faint, strong;
    for (int row = firstRow; row <= lastRow; ++row)
        for (int column = firstColumn; column <= lastColumn; ++column)
            (row % 4 == 0 && column % 4 == 0 ? strong : faint).append(QPointF(std::round(pan.x() + column * step) + 0.5, std::round(pan.y() + row * step) + 0.5));
    QColor ink = ground.lightness() < 128 ? QColor(255, 255, 255) : QColor(0, 0, 0);
    p.save();
    ink.setAlpha(34);
    p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap));
    p.drawPoints(faint.constData(), int(faint.size()));
    ink.setAlpha(76);
    p.setPen(QPen(ink, 2.4, Qt::SolidLine, Qt::RoundCap));
    p.drawPoints(strong.constData(), int(strong.size()));
    p.restore();
}

// The face of a node: lit along the top, its own colour below. Too small to show it, plain.
inline QBrush face(QRectF const& r, QColor const& color)
{
    if (r.height() < 14.0)
        return color;
    QLinearGradient light(r.topLeft(), r.bottomLeft());
    light.setColorAt(0.0, color.lighter(128));
    light.setColorAt(0.6, color);
    return light;
}

}  // namespace NodeCanvas
