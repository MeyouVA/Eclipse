#include "board/model/BoardReviewCues.h"
#include "board/model/BoardReviewNote.h"

#include <QCoreApplication>
#include <utility>

namespace BoardReviewCues {
namespace {
void report(QString* error, char const* text)
{
    if (error)
        *error = QCoreApplication::translate("BoardReviewCues", text);
}
}

std::optional<QString> fromText(QStringView text, QString* error)
{
    if (error)
        error->clear();
    constexpr auto tooLong = "A frame cue can contain at most 500 characters.";
    if (text.size() > 2 * maxCharacters) {
        report(error, tooLong);
        return std::nullopt;
    }
    auto normalized = BoardReviewNote::fromText(text);
    if (!normalized) {
        report(error, "Use plain cue text without control characters other than tabs and line breaks.");
        return std::nullopt;
    }
    if (normalized->isEmpty()) {
        report(error, "Enter cue text, or remove the cue.");
        return std::nullopt;
    }
    if (normalized->toUcs4().size() > maxCharacters) {
        report(error, tooLong);
        return std::nullopt;
    }
    return normalized;
}

std::optional<QVector<BoardReviewCue>> canonical(QVector<BoardReviewCue> const& cues, QString* error)
{
    if (error)
        error->clear();
    if (cues.size() > maxPerPanel) {
        report(error, "A panel can have at most eight frame cues.");
        return std::nullopt;
    }
    QVector<BoardReviewCue> result;
    int previous = 0;
    for (auto const& cue : cues) {
        if (cue.frame <= previous || cue.frame > maxPanelFrame) {
            report(error, "Use distinct, valid panel frames for the cues.");
            return std::nullopt;
        }
        auto text = fromText(cue.text, error);
        if (!text)
            return std::nullopt;
        result.append({cue.frame, std::move(*text)});
        previous = cue.frame;
    }
    return result;
}
}
