// Eclipse - bounds of the playback range drawn in the Timeline ruler.
#pragma once

#include <QRect>
#include <algorithm>
#include <optional>

namespace timeline_playback_range {

struct Brackets {
    int start;
    int stop;
    int left;
    int right;  // The boundary after the last playable frame.

    QRect startPost(int rulerHeight) const { return QRect(left, 2, 2, rulerHeight - 4); }
    QRect stopPost(int rulerHeight) const { return QRect(right - 2, 2, 2, rulerHeight - 4); }
};

inline std::optional<Brackets> brackets(int start, int stop, int frames, int origin, int cellWidth)
{
    stop = stop < 0 ? frames - 1 : std::min(stop, frames - 1);
    if (start < 0 || start > stop || (start == 0 && stop == frames - 1))
        return std::nullopt;
    return Brackets{start, stop, origin + start * cellWidth, origin + (stop + 1) * cellWidth};
}

} // namespace timeline_playback_range
