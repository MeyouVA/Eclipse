// Eclipse - the planning views: layer names that keep clear of one another.
#pragma once

#include <QColor>
#include <QPainter>
#include <QString>
#include <QVector>

#include <algorithm>
#include <array>

struct ViewLabel {
    QString text;
    QPointF at;         // where its line of writing begins
    QColor colour;
    bool first = false; // it has the first choice of place
};

// Writes the names, each as near to its own place as it can be without lying on another.
inline void paintViewLabels(QPainter& painter, QVector<ViewLabel> labels, QRectF const& within)
{
    std::stable_partition(labels.begin(), labels.end(), [](ViewLabel const& label) { return label.first; });
    QFontMetricsF const metrics(painter.font());
    QVector<QRectF> taken;
    for (ViewLabel const& label : std::as_const(labels)) {
        QRectF const wanted(label.at.x(), label.at.y() - metrics.ascent(), metrics.horizontalAdvance(label.text), metrics.height());
        QRectF box = wanted;
        for (int step : std::array{0, -1, 1, -2, 2, -3, 3, -4, 4, -5, 5, -6, 6}) {
            QRectF const tried = wanted.translated(0.0, step * metrics.height());
            bool const clear = std::none_of(taken.cbegin(), taken.cend(), [&](QRectF const& other) { return other.intersects(tried); });
            if (clear && (step == 0 || (tried.top() >= within.top() && tried.bottom() <= within.bottom()))) {
                box = tried;
                break;
            }
        }
        taken.push_back(box);
        // (A dark edge behind them, so that they are read over the artwork too.)
        QPointF const at(box.left(), box.top() + metrics.ascent());
        painter.setPen(QColor(18, 19, 24, 150));
        for (int x = -1; x <= 1; ++x)
            for (int y = -1; y <= 1; ++y)
                if (x != 0 || y != 0)
                    painter.drawText(at + QPointF(x, y), label.text);
        painter.setPen(label.colour);
        painter.drawText(at, label.text);
    }
}
