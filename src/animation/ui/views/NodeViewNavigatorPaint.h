#pragma once

#include <QPainter>
#include <QSet>
#include <QVector>

namespace NodeNavigator {

class SelectionMarks {
public:
    SelectionMarks(QPainter& painter, QVector<int> const& selected)
        : m_painter(painter), m_selected(selected.cbegin(), selected.cend())
    {
    }

    void drawBlock(QRectF rect, int id, bool current)
    {
        if (current)
            m_current = rect;
        else if (m_selected.contains(id))
            m_secondary.append(rect);
        else {
            m_painter.setBrush(QColor(150, 152, 158));
            m_painter.drawRect(rect);
        }
    }

    void drawHighlights()
    {
        QColor const accent(72, 190, 200);
        // Read as hollow selections even at the map's minimum block size. The current node stays solid.
        // Draw these over ordinary blocks whose reduced geometry may overlap the selection.
        for (QRectF const& rect : m_secondary) {
            QRect const outline = rect.adjusted(-1, -1, 1, 1).toAlignedRect();
            m_painter.fillRect(outline, accent);
            m_painter.fillRect(outline.adjusted(1, 1, -1, -1), QColor(44, 44, 46));
        }
        if (!m_current.isEmpty()) {
            m_painter.setBrush(accent);
            m_painter.drawRect(m_current);
        }
    }

private:
    QPainter& m_painter;
    QSet<int> const m_selected;
    QVector<QRectF> m_secondary;
    QRectF m_current;
};

}  // namespace NodeNavigator
