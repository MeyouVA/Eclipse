#pragma once

#include <QtTypes>

namespace BoardFrameNumbers {

// Frame labels are one-based; playback and project data remain zero-based.
constexpr qint64 display(int offset, qint64 index) { return qint64(offset) + index + 1; }

constexpr int index(int offset, int length, qint64 number)
{
    qint64 const first = display(offset, 0);
    qint64 const last = display(offset, qint64(length) - 1);
    return number >= first && number <= last ? int(number - first) : -1;
}

}
