// Eclipse - the painted scene brackets in the Timeline ruler, excluding their pointer tolerance.
#pragma once

#include <QRect>
#include <array>

namespace timeline_ruler_bracket {

inline std::array<QRect, 3> ink(int x, int height, bool end)
{
    int const foot = end ? x - 4 : x;
    return {QRect(x - 1, 0, 3, height), QRect(foot, 0, 5, 3), QRect(foot, height - 3, 5, 3)};
}

inline bool contains(QPoint pos, int x, int height, bool end)
{
    for (auto const& part : ink(x, height, end))
        if (part.contains(pos))
            return true;
    return false;
}

} // namespace timeline_ruler_bracket
