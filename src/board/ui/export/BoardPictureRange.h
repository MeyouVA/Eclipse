// Eclipse - an explicit, bounded Storyboard picture handoff with optional aligned audio.
#pragma once

#include <QSize>
#include <QString>
#include <QVector>
#include <functional>
#include <optional>

#include "board/model/BoardSoundtrackReference.h"
#include "board/ui/export/BoardReviewIllustrations.h"

class BoardDocument;
struct BoardProject;
struct BoardSpan;
namespace BoardPackedPicture { struct Proof; }

namespace board_picture_range {

constexpr int maxFrames = 120;
constexpr qint64 maxPixelsPerFrame = 4 * 1024 * 1024;
constexpr qint64 maxTotalPixels = 160 * 1024 * 1024;
constexpr qint64 maxPngBytes = 192 * 1024 * 1024;
constexpr int maxSide = 4096;

struct Plan {
    int first = 0;
    int end = 0;
    qsizetype firstRow = 0;
    qsizetype lastRow = 0;
    int displayOffset = 0;
    int digits = 6;
    QSize size;

    int count() const { return end - first; }
    qint64 display(int frame) const;
    QString fileName(int frame) const;
    QString folderName(bool withSoundtrack = false) const;
};

struct Source {
    QString path;
    std::optional<board_review_art::Source> plain;
    std::shared_ptr<BoardPackedPicture::Proof const> packed;
    bool operator==(Source const&) const = default;
};
std::optional<Source> currentSource(BoardDocument const& document);
BoardSoundtrackReference::Source inspectSoundtrack(BoardProject const& project, Source const& source);

struct Soundtrack {
    BoardSoundtrackReference::Source source;
    BoardSoundtrackReference::Plan plan;
};

std::optional<Plan> plan(BoardProject const& project, QVector<BoardSpan> const& spans,
                         int first, int end, QString& issue);
QString artworkProblem(BoardProject const& project, QVector<BoardSpan> const& spans, Plan const& plan);
enum class Result { Published, Cancelled, Failed };
Result publish(BoardProject const& project, QVector<BoardSpan> const& spans, Plan const& range,
               Source const& source, QString const& parent,
               std::optional<Soundtrack> const& soundtrack, std::function<bool(int)> const& step, QString& issue);

} // namespace board_picture_range