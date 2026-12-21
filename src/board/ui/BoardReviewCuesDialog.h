// Eclipse - native editor for the selected panel's local frame cues.
#pragma once

#include "board/model/BoardReviewCues.h"
#include <functional>

class BoardDocument;
class BoardPlayback;
class QDialog;

namespace BoardReviewCuesDialog {
struct Panel {
    int scene, panel;
    int start, length, projectOffset, playheadLocal;
    QString label;
    QVector<BoardReviewCue> existing;
};
struct Result {
    bool applied = false;
    std::optional<BoardReviewCue> visit;
};
Result show(QDialog& parent, BoardDocument& document, BoardPlayback& playback, Panel const& panel,
            std::function<QString()> const& ownerBlock, bool& applying);
}
