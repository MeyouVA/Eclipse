// Eclipse - open only verified local WAV media and publish a new reference atomically.
#include "board/model/BoardSoundtrackReference.h"

#include "board/model/BoardProject.h"
#include "board/model/BoardProjectJson.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <optional>
#include <utility>

#ifdef Q_OS_WIN
#include "platform/LocalFilesWindows.h"
#endif

namespace BoardSoundtrackReference {
namespace {
QString say(char const* text)
{
    return QCoreApplication::translate("BoardSoundtrackReference", text);
}

bool fail(QString* detail, char const* text)
{
    if (detail)
        *detail = say(text);
    return false;
}

#ifdef Q_OS_WIN
namespace Local = local_files_windows;

struct Wave {
    Format format;
    qsizetype pcmAt = 0;
    bool plainEditable = true;
};

Wave waveInfo(QByteArrayView file)
{
    auto const u16 = [&](qsizetype offset) { return qFromLittleEndian<quint16>(file.data() + offset); };
    auto const u32 = [&](qsizetype offset) { return qFromLittleEndian<quint32>(file.data() + offset); };
    if (file.size() < 12 || file.first(4) != "RIFF" || file.sliced(8, 4) != "WAVE" || qint64(u32(4)) + 8 != file.size())
        return {};
    Wave wave;
    int blocks = 0;
    qint64 dataBytes = 0;
    for (qsizetype i = 12; i < file.size();) {
        if (++blocks > 65536 || file.size() - i < 8)
            return {};
        QByteArrayView const kind = file.sliced(i, 4);
        qint64 const size = u32(i + 4);
        i += 8;
        if (size + (size & 1) > file.size() - i)
            return {};
        if (kind == "fmt ") {
            if (wave.format.rate || size < 16 || u16(i) != 1 || u16(i + 14) != 16)
                return {};
            int const channels = u16(i + 2);
            quint32 const rate = u32(i + 4);
            if ((channels != 1 && channels != 2) || rate < 8000 || rate > 192000
                || u16(i + 12) != channels * 2 || u32(i + 8) != rate * quint32(channels * 2))
                return {};
            wave.format.rate = int(rate);
            wave.format.channels = channels;
            wave.plainEditable = wave.plainEditable && (size == 16 || (size == 18 && u16(i + 16) == 0));
        } else if (kind == "data") {
            if (wave.pcmAt || !size)
                return {};
            dataBytes = size;
            wave.pcmAt = i;
            wave.plainEditable = wave.plainEditable && wave.format.rate != 0;
        } else if (kind != "JUNK" && kind != "PAD ") {
            wave.plainEditable = false;
        }
        i += qsizetype(size + (size & 1));
    }
    int const stride = wave.format.channels * 2;
    if (!stride || !wave.pcmAt || dataBytes % stride)
        return {};
    wave.format.sampleFrames = dataBytes / stride;
    return wave;
}

struct Input {
    Source description;
    Local::Directory project;
    Local::Handle board, audio, wav;
    Local::Stamp boardStamp, audioStamp, wavStamp;
    QByteArray bytes;
    qsizetype pcmAt = 0;

    bool sameDisk() const
    {
        auto const folder = Local::inspect(audio, true);
        return Local::inspect(board, false) == boardStamp && Local::inspect(wav, false) == wavStamp
            && folder && folder->id == audioStamp.id && Local::inspect(project.leaf(), true).has_value();
    }
};

Input openSource(BoardProject const& project, QString const& projectPath, QByteArrayView expectedContent = {}, bool editableClip = false)
{
    auto const denied = [](char const* problem) {
        Input unavailable;
        unavailable.description.issue = say(problem);
        return unavailable;
    };
    auto const& sound = project.sound;
    if (sound.asset.isEmpty())
        return denied("This storyboard has no soundtrack to export.");
    if (!BoardProjectJson::validSound(sound) || !sound.asset.endsWith(u".wav", Qt::CaseInsensitive))
        return denied("Soundtrack WAV export requires a local mono or stereo 16-bit PCM WAV.");
    auto path = Local::absolute(projectPath);
    if (!path || path->parts.size() < 2 || !path->parts.last().endsWith(u".ecb", Qt::CaseInsensitive))
        return denied("Open a regular Storyboard folder on a local Windows NTFS drive.");
    QString const manifest = path->parts.takeLast();
    auto projectFolder = Local::directory(*path);
    if (!projectFolder)
        return denied("The storyboard folder must be a regular local Windows NTFS folder without links.");
    Input input;
    input.project = std::move(*projectFolder);
    input.board = Local::openAt(input.project.leaf(), manifest, false, 0);
    input.audio = Local::openAt(input.project.leaf(), QStringLiteral("audio"), true, FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE);
    auto const board = Local::inspect(input.board, false), audio = Local::inspect(input.audio, true);
    if (!board || !audio || board->id.volume != input.project.identity().volume || audio->id.volume != board->id.volume)
        return denied("The storyboard and its audio folder must be ordinary files and folders in the same local project.");
    input.wav = Local::openAt(input.audio, sound.asset, false, FILE_READ_DATA);
    auto const wav = Local::inspect(input.wav, false);
    if (!wav || !wav->size || wav->id.volume != board->id.volume)
        return denied("The soundtrack is missing, unreadable, or linked. Use an ordinary WAV in this storyboard's audio folder.");
    if (wav->size > quint64(maxPcmBytes))
        return denied("The source WAV exceeds the 96 MiB inspection limit.");
    input.boardStamp = *board;
    input.audioStamp = *audio;
    input.wavStamp = *wav;
    input.bytes = Local::read(input.wav, wav->size);
    if (quint64(input.bytes.size()) != wav->size || !input.sameDisk())
        return denied("The storyboard or its WAV changed during inspection. Review it again.");
    if (!expectedContent.isEmpty() && QByteArrayView(QCryptographicHash::hash(input.bytes, QCryptographicHash::Sha256)) != expectedContent)
        return denied("The working soundtrack no longer matches the WAV from the opened pack.");
    auto const parsed = waveInfo(input.bytes);
    if (!parsed.format.rate)
        return denied("The soundtrack is not a complete mono or stereo 16-bit PCM WAV.");
    if (editableClip && !parsed.plainEditable)
        return denied("Use a plain PCM WAV without extra sound chunks or format extensions for an editable clip.");
    input.pcmAt = parsed.pcmAt;
    input.description.format = parsed.format;

    QByteArray metadata;
    QDataStream stamp(&metadata, QIODevice::WriteOnly);
    stamp.setByteOrder(QDataStream::LittleEndian);
    for (auto const& entry : input.project.ids)
        stamp << quint32(entry.volume) << entry.index;
    for (auto const& entry : {input.boardStamp, input.wavStamp})
        stamp << quint32(entry.id.volume) << entry.id.index << entry.size << entry.changed << entry.written;
    stamp << quint32(input.audioStamp.id.volume) << input.audioStamp.id.index;
    QCryptographicHash fingerprint(QCryptographicHash::Sha256);
    fingerprint.addData(metadata);
    fingerprint.addData(input.bytes);
    input.description.fingerprint = fingerprint.result();
    return input;
}

QByteArray wavHeader(Plan const& plan)
{
    QByteArray header(44, '\0');
    auto const tag = [&](qsizetype at, char const* text) { std::memcpy(header.data() + at, text, 4); };
    auto const u16 = [&](qsizetype at, quint16 value) { qToLittleEndian(value, header.data() + at); };
    auto const u32 = [&](qsizetype at, quint32 value) { qToLittleEndian(value, header.data() + at); };
    quint16 const stride = quint16(plan.format.channels * 2);
    quint32 const rate = quint32(plan.format.rate);
    quint32 const bytes = quint32(plan.sampleFrames * stride);
    tag(0, "RIFF");
    u32(4, bytes + 36);
    tag(8, "WAVE");
    tag(12, "fmt ");
    u32(16, 16);
    u16(20, 1);
    u16(22, quint16(plan.format.channels));
    u32(24, rate);
    u32(28, rate * stride);
    u16(32, stride);
    u16(34, 16);
    tag(36, "data");
    u32(40, bytes);
    return header;
}

struct Stage {
    Local::Handle file;
    bool published = false;
    ~Stage()
    {
        if (!published && file) {
            FILE_DISPOSITION_INFO discard{TRUE};
            SetFileInformationByHandle(file.ptr, FileDispositionInfo, &discard, sizeof discard);
        }
    }

    bool write(QByteArrayView bytes) const
    {
        DWORD actual = 0;
        return bytes.isEmpty() || (WriteFile(file.ptr, bytes.data(), DWORD(bytes.size()), &actual, nullptr) && actual == bytes.size());
    }

};

std::optional<Plan> checkedPlan(BoardProject const& project, Input const& input, Plan const& reviewed, QString* error)
{
    qint64 boardEnd = 0;
    for (auto const& shot : project.shots)
        for (auto const& panel : shot.panels) {
            if (panel.length <= 0 || boardEnd + panel.length > std::numeric_limits<int>::max()) {
                fail(error, "The storyboard's current frame grid is invalid.");
                return {};
            }
            boardEnd += panel.length;
        }
    Scope const scope{reviewed.scope.first, reviewed.scope.end, int(boardEnd)};
    Plan plan = prepare(project.sound, project.fps, project.startFrame, scope, input.description.format);
    if (!plan.issue.isEmpty() || plan != reviewed) {
        fail(error, "The soundtrack's reviewed frame or sample range changed. Open the export again.");
        return {};
    }
    return plan;
}

std::optional<int> exactCutFrameCount(BoardProject const& project)
{
    qint64 frames = 0;
    for (auto const& shot : project.shots)
        for (auto const& panel : shot.panels) {
            if (panel.length <= 0 || frames + panel.length > std::numeric_limits<int>::max())
                return {};
            frames += panel.length;
        }
    return int(frames);
}

std::optional<QByteArrayView> sourcePcm(Input const& input, Plan const& plan)
{
    int const stride = plan.format.channels * 2;
    QByteArrayView const samples(input.bytes);
    auto const sourceAt = input.pcmAt + qsizetype(plan.sourceFirst * stride);
    auto const bytes = qsizetype(plan.copy * stride);
    if (!plan.copy)
        return QByteArrayView();
    if (sourceAt < input.pcmAt || sourceAt > samples.size() || bytes > samples.size() - sourceAt)
        return {};
    return samples.sliced(sourceAt, bytes);
}

bool writeWave(Plan const& plan, QByteArrayView samples, WaveSink const& write)
{
    auto const zeros = [&](qint64 total) {
        constexpr qsizetype block = 64 * 1024;
        if (!total)
            return true;
        QByteArray const zero(block, '\0');
        while (total > 0) {
            auto const count = std::min<qint64>(total, block);
            if (!write(QByteArrayView(zero).first(qsizetype(count))))
                return false;
            total -= count;
        }
        return true;
    };
    int const stride = plan.format.channels * 2;
    return write(wavHeader(plan)) && zeros(plan.lead * stride)
        && (samples.isEmpty() || write(samples)) && zeros(plan.tail * stride);
}

#endif
} // namespace

struct PinnedWave::Data {
#ifdef Q_OS_WIN
    Input input;
    Plan plan;
    std::optional<EditableClip> editable;
#endif
};

PinnedWave::PinnedWave(std::unique_ptr<Data> data) : m_data(std::move(data)) {}
PinnedWave::~PinnedWave() = default;

std::unique_ptr<PinnedWave> PinnedWave::open(BoardProject const& project, QString const& path, Source const& reviewedSource,
                                           Plan const& reviewedPlan, QString* error)
{
    if (error)
        error->clear();
#ifdef Q_OS_WIN
    if (!reviewedSource.issue.isEmpty() || !reviewedPlan.issue.isEmpty()) {
        fail(error, "The storyboard or its reviewed audio range changed. Open the export again.");
        return {};
    }
    auto input = openSource(project, path);
    if (!input.description.issue.isEmpty() || input.description != reviewedSource) {
        fail(error, "The soundtrack changed or is no longer safely readable. Open the export again.");
        return {};
    }
    auto const plan = checkedPlan(project, input, reviewedPlan, error);
    if (!plan)
        return {};
    if (!sourcePcm(input, *plan)) {
        fail(error, "The reviewed sample window is not present in this WAV.");
        return {};
    }
    return std::unique_ptr<PinnedWave>(new PinnedWave(std::make_unique<Data>(Data{std::move(input), *plan, std::nullopt})));
#else
    Q_UNUSED(project);
    Q_UNUSED(path);
    Q_UNUSED(reviewedSource);
    Q_UNUSED(reviewedPlan);
    fail(error, "Soundtrack WAV export currently requires a local Windows NTFS folder.");
    return {};
#endif
}

std::unique_ptr<PinnedWave> PinnedWave::openEditableClip(BoardProject const& project, QString const& path,
    Source const& reviewedSource, EditableClip const& reviewedClip, QString* error)
{
    if (error)
        error->clear();
#ifdef Q_OS_WIN
    auto input = openSource(project, path, {}, true);
    if (!input.description.issue.isEmpty() || input.description != reviewedSource) {
        fail(error, "The soundtrack changed or is no longer safely readable. Review the cut again.");
        return {};
    }
    auto const count = exactCutFrameCount(project);
    if (!count || !reviewedClip.issue.isEmpty()) {
        fail(error, "The reviewed storyboard timing is no longer available.");
        return {};
    }
    auto const& scope = reviewedClip.wave.scope;
    auto const checked = prepareEditableClip(project.sound, project.fps, project.startFrame,
        Scope{scope.first, scope.end, *count}, input.description.format);
    if (!checked.issue.isEmpty() || checked != reviewedClip || !sourcePcm(input, checked.wave)) {
        fail(error, "The exact reviewed clip or sample window changed. Review the cut again.");
        return {};
    }
    return std::unique_ptr<PinnedWave>(new PinnedWave(std::make_unique<Data>(Data{std::move(input), checked.wave, checked})));
#else
    Q_UNUSED(project);
    Q_UNUSED(path);
    Q_UNUSED(reviewedSource);
    Q_UNUSED(reviewedClip);
    fail(error, "Editable soundtrack copies currently require a local Windows NTFS folder.");
    return {};
#endif
}

bool PinnedWave::attachEditableClip(BoardProject& cut) const
{
#ifdef Q_OS_WIN
    if (!m_data->editable || cut.sound != BoardSound{})
        return false;
    auto const& clip = *m_data->editable;
    auto const count = exactCutFrameCount(cut);
    if (!count || *count != clip.wave.scope.end - clip.wave.scope.first || cut.fps != clip.fps
        || qint64(cut.startFrame) + 1 != clip.wave.firstDisplay || clip.localStart < 0
        || clip.length <= 0 || qint64(clip.localStart) + clip.length > *count)
        return false;
    cut.sound = {QStringLiteral("6375742d736f756e64747261636b3031.wav"), say("Cut soundtrack"),
        clip.localStart, clip.length, clip.muted, 0};
    return true;
#else
    Q_UNUSED(cut);
    return false;
#endif
}

quint64 PinnedWave::byteCount() const
{
#ifdef Q_OS_WIN
    auto const& plan = m_data->plan;
    return quint64(44 + plan.sampleFrames * plan.format.channels * 2);
#else
    return 0;
#endif
}

bool PinnedWave::write(WaveSink const& sink) const
{
#ifdef Q_OS_WIN
    auto const samples = sourcePcm(m_data->input, m_data->plan);
    return samples && writeWave(m_data->plan, *samples, sink);
#else
    Q_UNUSED(sink);
    return false;
#endif
}

bool PinnedWave::sourceUnchanged() const
{
#ifdef Q_OS_WIN
    auto const& input = m_data->input;
    if (!input.sameDisk())
        return false;
    // Check exact bytes on the held WAV handle without allocating a second full source.
    QByteArrayView const reviewed(input.bytes);
    for (qsizetype at = 0; at < reviewed.size();) {
        auto const count = std::min<qsizetype>(reviewed.size() - at, 512 * 1024);
        auto const bytes = Local::read(input.wav, quint64(count), at == 0);
        if (QByteArrayView(bytes) != reviewed.sliced(at, count))
            return false;
        at += count;
    }
    return input.sameDisk();
#else
    return false;
#endif
}

Source inspect(BoardProject const& project, QString const& projectPath)
{
#ifdef Q_OS_WIN
    return openSource(project, projectPath).description;
#else
    Q_UNUSED(project);
    Q_UNUSED(projectPath);
    return {{}, {}, say("Soundtrack WAV export currently requires a local Windows NTFS folder.")};
#endif
}

Source inspectEditableClip(BoardProject const& project, QString const& projectPath)
{
#ifdef Q_OS_WIN
    return openSource(project, projectPath, {}, true).description;
#else
    Q_UNUSED(project);
    Q_UNUSED(projectPath);
    return {{}, {}, say("Editable soundtrack copies currently require a local Windows NTFS folder.")};
#endif
}

Source inspectUnpacked(BoardProject const& project, QString const& projectPath, QByteArrayView content)
{
#ifdef Q_OS_WIN
    if (content.size() == QCryptographicHash::hashLength(QCryptographicHash::Sha256))
        return openSource(project, projectPath, content).description;
#else
    Q_UNUSED(project);
    Q_UNUSED(projectPath);
    Q_UNUSED(content);
#endif
    return {{}, {}, say("This pack's working soundtrack could not be verified.")};
}

bool saveNew(BoardProject const& project, QString const& projectPath, Source const& reviewedSource,
             Plan const& reviewedPlan, QString const& destination, std::function<bool()> const& stillCurrent, QString* error)
{
#ifdef Q_OS_WIN
    if (error)
        error->clear();
    if (!reviewedSource.issue.isEmpty() || !reviewedPlan.issue.isEmpty() || (stillCurrent && !stillCurrent()))
        return fail(error, "The storyboard or its reviewed audio range changed. Open the export again.");
    auto path = Local::absolute(destination);
    if (!path || path->parts.size() < 2 || !path->parts.last().endsWith(u".wav", Qt::CaseInsensitive))
        return fail(error, "Choose a new .wav file in an existing local Windows NTFS folder.");
    QString const target = path->parts.takeLast();
    auto output = Local::directory(*path, FILE_TRAVERSE | FILE_ADD_FILE);
    if (!output)
        return fail(error, "The destination must be an existing writable local NTFS folder without links.");
    if (!Local::absent(output->leaf(), target))
        return fail(error, "That destination already exists or cannot be used. Existing files are never replaced.");

    auto const input = openSource(project, projectPath);
    if (!input.description.issue.isEmpty() || input.description != reviewedSource)
        return fail(error, "The soundtrack changed or is no longer safely readable. Open the export again.");
    auto const plan = checkedPlan(project, input, reviewedPlan, error);
    if (!plan)
        return false;
    if (std::find(output->ids.cbegin(), output->ids.cend(), input.project.identity()) != output->ids.cend())
        return fail(error, "Choose a destination outside the open storyboard's own folder.");

    auto const samples = sourcePcm(input, *plan);
    if (!samples)
        return fail(error, "The reviewed sample window is not present in this WAV.");
    QString const leaf = QStringLiteral(".eclipse-wav-") + QUuid::createUuid().toString(QUuid::Id128);
    Stage stage{Local::openAt(output->leaf(), leaf, false, DELETE | FILE_WRITE_DATA, 0, FILE_CREATE)};
    if (!Local::inspect(stage.file, false) || !writeWave(*plan, *samples, [&](QByteArrayView bytes) { return stage.write(bytes); })
        || !FlushFileBuffers(stage.file.ptr))
        return fail(error, "The complete WAV could not be written. No reference was published.");
    auto const complete = Local::inspect(stage.file, false);
    if (!complete || complete->size != quint64(44 + plan->sampleFrames * plan->format.channels * 2))
        return fail(error, "The new WAV could not be verified. No reference was published.");
    if ((stillCurrent && !stillCurrent()) || !input.sameDisk() || !Local::inspect(output->leaf(), true))
        return fail(error, "The storyboard or destination changed during export. No reference was published.");

    stage.published = Local::renameNewAt(stage.file, output->leaf(), target);
    if (!stage.published)
        return fail(error, "The new WAV could not be published. A newly occupied name was not replaced.");
    return true;
#else
    Q_UNUSED(project);
    Q_UNUSED(projectPath);
    Q_UNUSED(reviewedSource);
    Q_UNUSED(reviewedPlan);
    Q_UNUSED(destination);
    Q_UNUSED(stillCurrent);
    return fail(error, "Soundtrack WAV export currently requires a local Windows NTFS folder.");
#endif
}

} // namespace BoardSoundtrackReference
