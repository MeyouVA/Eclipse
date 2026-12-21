// Eclipse - bounded, local-only editorial notes. Not a caption or exchange field.
#pragma once

#include "EclipseExport.h"

#include <QString>
#include <QStringView>

#include <optional>

namespace BoardReviewNote {
inline constexpr qsizetype maxCharacters = 2000; // Unicode scalar values after line ending normalization.
inline constexpr qsizetype maxBoardUnits = 200000;

// Return canonical plain text, or no value on invalid input. Blank text clears the note.
ECLIPSE_BOARD_MODEL_API std::optional<QString> fromText(QStringView text, QString* problem = nullptr);
}
