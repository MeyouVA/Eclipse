#pragma once

#include "board/model/BoardCamera.h"
#include "board/model/BoardReviewCues.h"
#include "model/scene/Drawing.h"
#include "model/scene/Storyboard.h"

struct BoardLayer {
    enum class Kind { Vector, Bitmap };

    QString name;
    Kind kind = Kind::Vector;
    bool visible = true;
    Drawing drawing;
    bool locked = false;
};

struct BoardPanel : Storyboard::Panel {
    enum class ReviewStatus : unsigned char { NotMarked, NeedsRevision, ReadyForReview, Approved };

    QVector<BoardLayer> layers;
    QVector<BoardCameraKey> camera;
    // A manual editorial mark, not a statement that current artwork was checked.
    ReviewStatus reviewStatus = ReviewStatus::NotMarked;
    QString reviewExchangeId = {}; // optional durable identity, shared only by deliberate copies of the review cut
    QString reviewNote = {}; // Private editorial prose saved in the board, not a caption or exchange field.
    QVector<BoardReviewCue> reviewCues = {};
};

struct BoardShot {
    QString name;
    QString sequence;
    QString act;
    QVector<BoardPanel> panels;
    int dissolve = 0;
    bool namesLocked = false;
};

struct BoardSound {
    QString asset;
    QString name;
    int start = 0;
    int length = 0;
    bool muted = false;
    int sourceOffset = 0;
    bool operator==(BoardSound const&) const = default;
    BoardSound within(int first, int end) const;
};

struct BoardSpan {
    int shot;
    int panel;
    int start;
    int length;
};
