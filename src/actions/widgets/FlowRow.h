// Eclipse - widgets side by side that go on to the next line when there is no room, a name kept on the line of what it names.
#pragma once

#include <QLabel>
#include <QLayout>
#include <QStyle>
#include <QWidget>

#include <algorithm>

class FlowRow final : public QLayout {
public:
    explicit FlowRow(QWidget* parent = nullptr, int lineSpacing = 4) : QLayout(parent), m_lineSpacing(lineSpacing) {}
    ~FlowRow() override
    {
        for (Cell const& cell : std::as_const(m_cells))
            delete cell.item;
    }
    // (As a box layout's: one with a stretch takes up what is left of its line.)
    void addWidget(QWidget* widget, int stretch = 0)
    {
        m_nextStretch = stretch;
        QLayout::addWidget(widget);
        m_nextStretch = 0;
    }
    void addStretch(int = 0) {}
    void addItem(QLayoutItem* item) override { m_cells.push_back({item, m_nextStretch}); }
    int count() const override { return int(m_cells.size()); }
    QLayoutItem* itemAt(int i) const override { return i >= 0 && i < count() ? m_cells[i].item : nullptr; }
    QLayoutItem* takeAt(int i) override { return i >= 0 && i < count() ? m_cells.takeAt(i).item : nullptr; }
    Qt::Orientations expandingDirections() const override { return Qt::Horizontal; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
    QSize sizeHint() const override
    {
        int width = 0, height = 0;
        for (Cell const& cell : m_cells)
            if (!cell.item->isEmpty()) {
                width += cell.item->sizeHint().width() + (width ? gap() : 0);
                height = std::max(height, cell.item->sizeHint().height());
            }
        QMargins const m = contentsMargins();
        return QSize(width + m.left() + m.right(), height + m.top() + m.bottom());
    }
    QSize minimumSize() const override
    {
        QSize most;
        for (int i = 0; i < count(); i = next(i))
            most = most.expandedTo(QSize(widthOf(i, true), heightOf(i)));
        QMargins const m = contentsMargins();
        return most + QSize(m.left() + m.right(), m.top() + m.bottom());
    }
    void setGeometry(QRect const& rect) override
    {
        QLayout::setGeometry(rect);
        arrange(rect, true);
    }

private:
    struct Cell {
        QLayoutItem* item;
        int stretch;
    };
    int gap() const { return std::max(0, spacing()); }
    // A label and what follows it are one piece.
    int next(int i) const
    {
        bool const name = qobject_cast<QLabel*>(m_cells[i].item->widget()) && i + 1 < count();
        return i + (name ? 2 : 1);
    }
    static int cellWidth(Cell const& cell, bool least)
    {
        return cell.item->isEmpty() ? 0 : least ? cell.item->minimumSize().width() : std::max(cell.item->sizeHint().width(), cell.item->minimumSize().width());
    }
    int widthOf(int i, bool least) const
    {
        int width = 0;
        for (int k = i; k < next(i); ++k)
            if (int const one = cellWidth(m_cells[k], least))
                width += one + (width ? gap() : 0);
        return width;
    }
    int heightOf(int i) const
    {
        int height = 0;
        for (int k = i; k < next(i); ++k)
            if (!m_cells[k].item->isEmpty())
                height = std::max(height, m_cells[k].item->sizeHint().height());
        return height;
    }
    int arrange(QRect const& whole, bool place) const
    {
        QRect const rect = whole.marginsRemoved(contentsMargins());
        int y = rect.y(), line = 0;
        for (int first = 0; first < count();) {
            int width = 0, height = 0, stretch = 0, last = first;
            while (last < count()) {
                int const wide = widthOf(last, false);
                if (width && wide && width + gap() + wide > rect.width())
                    break;
                width += wide + (width && wide ? gap() : 0);
                height = std::max(height, heightOf(last));
                for (int k = last; k < next(last); ++k)
                    stretch += m_cells[k].item->isEmpty() ? 0 : m_cells[k].stretch;
                last = next(last);
            }
            if (height > 0) {
                if (line++)
                    y += m_lineSpacing;
                if (place)
                    placeLine(first, last, rect, y, height, rect.width() - width, stretch);
                y += height;
            }
            first = last;
        }
        return y - whole.y() + contentsMargins().bottom();
    }
    void placeLine(int first, int last, QRect const& rect, int y, int height, int spare, int stretch) const
    {
        int x = rect.x();
        for (int k = first; k < last; ++k) {
            Cell const& cell = m_cells[k];
            if (cell.item->isEmpty())
                continue;
            int width = cellWidth(cell, false);
            if (spare > 0 && cell.stretch > 0)
                width += spare * cell.stretch / stretch;
            else if (spare < 0)
                width = std::max(cell.item->minimumSize().width(), std::min(width, rect.right() + 1 - x));
            width = std::min(width, cell.item->maximumSize().width());
            int const tall = std::min(height, std::max(cell.item->sizeHint().height(), cell.item->minimumSize().height()));
            QRect const at(x, y + (height - tall) / 2, width, tall);
            cell.item->setGeometry(QStyle::visualRect(parentWidget() ? parentWidget()->layoutDirection() : Qt::LeftToRight, rect, at));
            x += width + gap();
        }
    }
    QList<Cell> m_cells;
    int m_nextStretch = 0;
    int const m_lineSpacing;
};
