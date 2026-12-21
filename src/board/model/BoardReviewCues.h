// Eclipse - private review text anchored to a panel's own frame numbers.
#pragma once

#include "EclipseExport.h"
#include <QString>
#include <QStringView>
#include <QVector>
#include <optional>

struct BoardReviewCue {
    int frame = 1; // Inclusive one-based panel frame, even if a later trim makes it unavailable.
    QString text;
    bool operator==(BoardReviewCue const&) const = default;
};

namespace BoardReviewCues {
inline constexpr int maxPerPanel = 8;
inline constexpr int maxPanelFrame = 1000000;
inline constexpr qsizetype maxCharacters = 500;
inline constexpr qsizetype maxBoardCues = 2048;
inline constexpr qsizetype maxBoardUnits = 200000;

ECLIPSE_BOARD_MODEL_API std::optional<QString> fromText(QStringView text, QString* error = nullptr);
ECLIPSE_BOARD_MODEL_API std::optional<QVector<BoardReviewCue>> canonical(QVector<BoardReviewCue> const& cues, QString* error = nullptr);

struct Budget {
    qsizetype count = 0, units = 0;
    bool add(QVector<BoardReviewCue> const& cues)
    {
        count += cues.size();
        for (auto const& cue : cues)
            units += cue.text.size();
        return count <= maxBoardCues && units <= maxBoardUnits;
    }
};
}
