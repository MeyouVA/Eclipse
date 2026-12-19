#pragma once

#include <QRect>
#include <algorithm>

namespace timeline_header_layout {

struct Layout {
    int viewportWidth;
    int switchWidth;
    int wideNameStart;

    static constexpr int switchInset = 3;
    static constexpr int switchCount = 5;
    static constexpr int minimumHeader = 210;

    int compactSavings() const
    {
        constexpr int twoDefaultCells = 16;
        constexpr int minimumSwitch = 13;
        // Reserve two 8px time cells where the switch spacing can spare the room.
        return std::clamp(minimumHeader + twoDefaultCells - viewportWidth, 0, switchCount * (switchWidth - minimumSwitch));
    }

    int headerWidth(int maximumWidth) const
    {
        constexpr int rulerRoom = 88;
        return std::clamp(viewportWidth - rulerRoom, minimumHeader - compactSavings(), maximumWidth);
    }

    int nameStart() const { return wideNameStart - compactSavings(); }

    QRect switchRect(int column, int y, int height) const
    {
        int const band = nameStart() - 2 * switchInset;
        int const start = column * band / switchCount;
        int const end = (column + 1) * band / switchCount;
        return QRect(switchInset + start, y, end - start, height);
    }

    int switchAt(int x) const
    {
        for (int column = 0; column < switchCount; ++column) {
            if (switchRect(column, 0, 1).contains(x, 0))
                return column;
        }
        return -1;
    }
};

}  // namespace timeline_header_layout
