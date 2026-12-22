// Eclipse - sound-only, frame-aligned review exports from a Storyboard.
#pragma once

#include "EclipseExport.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <functional>
#include <memory>

struct BoardProject;
struct BoardSound;

namespace BoardSoundtrackReference {

inline constexpr qint64 maxPcmBytes = 96 * 1024 * 1024;
inline constexpr qint64 maxEditablePcmBytes = 32 * 1024 * 1024;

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

struct EditableClip {
    Plan wave;
    double fps = 0.0;
    int localStart = 0, length = 0;
    bool muted = false;
    QString issue;
    bool operator==(EditableClip const&) const = default;
};

using WaveSink = std::function<bool(QByteArrayView)>;

// Holds the exact reviewed local input until the caller finishes its own atomic publication.
class ECLIPSE_BOARD_MODEL_API PinnedWave {
public:
    static std::unique_ptr<PinnedWave> open(BoardProject const& project, QString const& path,
        Source const& reviewedSource, Plan const& reviewedPlan, QString* error);
    static std::unique_ptr<PinnedWave> openEditableClip(BoardProject const& project, QString const& path,
        Source const& reviewedSource, EditableClip const& reviewedClip, QString* error);
    ~PinnedWave();
    quint64 byteCount() const;
    bool write(WaveSink const& sink) const;
    bool sourceUnchanged() const;
    bool attachEditableClip(BoardProject& cut) const;

private:
    struct Data;
    explicit PinnedWave(std::unique_ptr<Data> data);
    std::unique_ptr<Data> m_data;
};

ECLIPSE_BOARD_MODEL_API Plan prepare(BoardSound const& sound, double fps, int displayOffset, Scope scope, Format format);
ECLIPSE_BOARD_MODEL_API Source inspect(BoardProject const& project, QString const& projectPath);
ECLIPSE_BOARD_MODEL_API Source inspectEditableClip(BoardProject const& project, QString const& projectPath);
ECLIPSE_BOARD_MODEL_API EditableClip prepareEditableClip(BoardSound const& sound, double fps, int displayOffset, Scope scope, Format format);
// Reuse the PCM inspector only after the caller pins the current unpacked member.
ECLIPSE_BOARD_MODEL_API Source inspectUnpacked(BoardProject const& project, QString const& projectPath, QByteArrayView content);
ECLIPSE_BOARD_MODEL_API bool saveNew(BoardProject const& project, QString const& projectPath, Source const& reviewedSource,
    Plan const& reviewedPlan, QString const& destination, std::function<bool()> const& stillCurrent, QString* error);

} // namespace BoardSoundtrackReference
