// Eclipse - pin the ordinary local Storyboard file without loading it or its assets.
#pragma once

#include "board/ui/export/BoardReviewIllustrations.h"
#include "platform/LocalFilesWindows.h"

namespace board_local_picture {
namespace Local = local_files_windows;

struct PinnedSource {
    Local::Directory parent;
    Local::Handle handle;
    board_review_art::Source stamp;
};

inline board_review_art::Source sourceStamp(QString const& path, Local::Stamp const& info)
{
    return {path, info.id.volume, info.id.index, info.size, info.changed, info.written};
}

inline std::optional<PinnedSource> pinSource(QString const& filename)
{
    auto path = Local::absolute(filename);
    if (!path || path->parts.isEmpty() || !path->parts.last().endsWith(u".ecb", Qt::CaseInsensitive))
        return std::nullopt;
    QString const leaf = path->parts.takeLast();
    auto directory = Local::directory(*path);
    if (!directory)
        return std::nullopt;
    auto file = Local::openAt(directory->leaf(), leaf, false, 0);
    auto const info = Local::inspect(file, false);
    if (!info)
        return std::nullopt;
    return PinnedSource{std::move(*directory), std::move(file), sourceStamp(filename, *info)};
}
} // namespace board_local_picture