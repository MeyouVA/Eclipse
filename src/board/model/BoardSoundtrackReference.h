// Eclipse - sound-only, frame-aligned review exports from a Storyboard.
#pragma once

#include "EclipseExport.h"

#include <QByteArray>
#include <QString>

#include <functional>

struct BoardProject;
struct BoardSound;

namespace BoardSoundtrackReference {

inline constexpr qint64 maxPcmBytes = 96 * 1024 * 1024;

struct Format {
    int rate = 0;
    int channels = 0;
    qint64 sampleFrames = 0;
    bool operator==(Format const&) const = default;
};

struct Source {
    Format format;
    QByteArray fingerprint;
    QString issue;
    bool operator==(Source const&) const = default;
};

struct Scope {
    int first = 0, end = 0, boardEnd = 0;
    bool operator==(Scope const&) const = default;
};

struct Plan {
    enum class Silence { None, Muted, OutsideClip, AfterSource };
    Scope scope;
    Format format;
    qint64 firstDisplay = 0, lastDisplay = 0;
    qint64 sampleFrames = 0, lead = 0, sourceFirst = 0, copy = 0, tail = 0;
    Silence silence = Silence::None;
    QString issue;
    bool operator==(Plan const&) const = default;
};

ECLIPSE_BOARD_MODEL_API Plan prepare(BoardSound const& sound, double fps, int displayOffset, Scope scope, Format format);
ECLIPSE_BOARD_MODEL_API Source inspect(BoardProject const& project, QString const& projectPath);
ECLIPSE_BOARD_MODEL_API bool saveNew(BoardProject const& project, QString const& projectPath, Source const& reviewedSource,
    Plan const& reviewedPlan, QString const& destination, std::function<bool()> const& stillCurrent, QString* error);

} // namespace BoardSoundtrackReference
