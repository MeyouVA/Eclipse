// Eclipse - exposure block feedback shared by the Timeline and Xsheet.
#pragma once

#include <QPainter>
#include <algorithm>

inline void paintCellDropPreview(QPainter& p, QRect const& outline, QRect const& visibleGrid, bool locked)
{
    if (!locked) {
        p.setPen(QPen(Qt::white, 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(outline);
        return;
    }

    QColor const red(255, 139, 123);
    p.fillRect(outline, QColor(167, 46, 41, 64));
    p.setPen(QPen(red, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(outline);

    // Keep the cross in view even when a scroll rail clips the landing rectangle.
    QRectF const visible = QRectF(outline.intersected(visibleGrid)).intersected(p.clipBoundingRect());
    qreal const radius = std::min({5.0, (visible.width() - 3.0) / 2.0, (visible.height() - 3.0) / 2.0});
    if (radius < 1.0)
        return;
    QPointF const mid = visible.center(), a(radius, radius), b(radius, -radius);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(42, 25, 27), 3, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(mid - a, mid + a);
    p.drawLine(mid - b, mid + b);
    p.setPen(QPen(red, 1.5, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(mid - a, mid + a);
    p.drawLine(mid - b, mid + b);
    p.restore();
}
