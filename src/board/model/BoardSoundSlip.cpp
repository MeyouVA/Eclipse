// Eclipse - change only which source frames a Storyboard soundtrack uses.
#include "board/model/BoardSoundSlipSource.h"

#include "audio/sound/Sound.h"
#include "board/model/BoardDocument.h"
#include "board/model/BoardProjectJson.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {

constexpr qint64 maxWavBytes = 96 * 1024 * 1024;
constexpr int maxChunks = 65536;

QString slipText(char const* message)
{
    return QCoreApplication::translate("BoardSoundSlip", message);
}

bool samePath(QString const& first, QString const& second)
{
#ifdef Q_OS_WIN
    return first.compare(second, Qt::CaseInsensitive) == 0;
#else
    return first == second;
#endif
}

QString localWav(BoardProject const& project, QString const& projectFile)
{
    if (projectFile.isEmpty() || project.sound.asset.isEmpty() || !BoardProjectJson::validSound(project.sound))
        return {};
    QDir const folder = QFileInfo(projectFile).dir();
    QFileInfo const audio(folder.filePath(QStringLiteral("audio")));
    QFileInfo const file(project.audioPath(projectFile));
    QString const root = folder.canonicalPath();
    QString const audioPath = audio.canonicalFilePath();
    if (root.isEmpty() || audioPath.isEmpty() || !audio.isDir() || audio.isSymLink() || audio.isJunction()
        || !samePath(audioPath, QDir(root).filePath(QStringLiteral("audio")))
        || !file.isFile() || file.isSymLink() || file.isJunction())
        return {};
    QString const resolved = file.canonicalFilePath();
    if (!samePath(resolved, QDir(audioPath).filePath(project.sound.asset)))
        return {};
    return resolved;
}

struct Wave {
    int rate = 0;
    int channels = 0;
    qsizetype at = 0;
    qsizetype bytes = 0;
};

Wave waveInfo(QByteArray const& bytes)
{
    auto const u16 = [&](qsizetype at) { return qFromLittleEndian<quint16>(bytes.constData() + at); };
    auto const u32 = [&](qsizetype at) { return qFromLittleEndian<quint32>(bytes.constData() + at); };
    if (bytes.size() < 12 || !bytes.startsWith("RIFF") || QByteArrayView(bytes).sliced(8, 4) != "WAVE"
        || qint64(u32(4)) + 8 != bytes.size())
        return {};
    Wave wave;
    int chunks = 0;
    for (qsizetype pos = 12; pos < bytes.size();) {
        if (++chunks > maxChunks || bytes.size() - pos < 8)
            return {};
        QByteArrayView const tag = QByteArrayView(bytes).sliced(pos, 4);
        qint64 const length = u32(pos + 4);
        pos += 8;
        if (length + (length & 1) > bytes.size() - pos)
            return {};
        if (tag == "fmt ") {
            if (wave.rate || length < 16 || u16(pos) != 1 || u16(pos + 14) != 16)
                return {};
            int const channels = u16(pos + 2);
            auto const rate = u32(pos + 4);
            if (channels < 1 || channels > 2 || rate < 8000 || rate > 192000
                || u16(pos + 12) != channels * 2 || u32(pos + 8) != rate * quint32(channels * 2))
                return {};
            wave.rate = int(rate);
            wave.channels = channels;
        } else if (tag == "data") {
            if (wave.at || !length)
                return {};
            wave.at = pos;
            wave.bytes = qsizetype(length);
        }
        pos += qsizetype(length + (length & 1));
    }
    if (!wave.rate || !wave.at || wave.bytes % (wave.channels * 2))
        return {};
    return wave;
}

bool validRate(double fps)
{
    return std::isfinite(fps) && fps >= 1.0 && fps <= 240.0;
}

} // namespace

BoardSoundSlipSource BoardSoundSlipSource::read(BoardProject const& project, QString const& projectFile, bool waveform)
{
    BoardSoundSlipSource result;
    auto const fail = [&](QString const& issue) {
        result.m_issue = issue;
        return result;
    };
    QString const path = localWav(project, projectFile);
    if (path.isEmpty())
        return fail(slipText("The soundtrack must be a regular audio file in this storyboard's audio folder."));
    if (QFileInfo(path).suffix().compare(QLatin1String("wav"), Qt::CaseInsensitive) != 0)
        return fail(slipText("Slip Soundtrack supports mono or stereo 16-bit PCM WAV."));
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly) || input.isSequential() || input.size() <= 0)
        return fail(slipText("The soundtrack could not be read."));
    qint64 const size = input.size();
    if (size > maxWavBytes)
        return fail(slipText("Slip Soundtrack supports WAV files up to 96 MiB."));
    QByteArray const bytes = input.read(size + 1);
    if (bytes.size() != size || input.error() != QFileDevice::NoError || !samePath(path, localWav(project, projectFile)))
        return fail(slipText("The soundtrack changed while it was being read. Open Slip Soundtrack again."));
    auto const wave = waveInfo(bytes);
    if (!wave.rate)
        return fail(slipText("The soundtrack is not a complete mono or stereo 16-bit PCM WAV."));
    result.m_signature = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    result.m_rate = wave.rate;
    result.m_channels = wave.channels;
    result.m_pcmFrames = wave.bytes / (wave.channels * 2);
    if (waveform) {
        result.m_pcm = bytes.sliced(wave.at, wave.bytes);
        result.m_peaks.reserve((result.m_pcmFrames + peakBlock - 1) / peakBlock);
        for (qint64 start = 0; start < result.m_pcmFrames; start += peakBlock) {
            quint16 peak = 0;
            qint64 const end = std::min(start + peakBlock, result.m_pcmFrames);
            for (qint64 i = start; i < end; ++i)
                peak = std::max(peak, result.peakAt(i));
            result.m_peaks.append(peak);
        }
    }
    return result;
}

int BoardSoundSlipSource::maximumOffset(int length, double fps) const
{
    if (!m_rate || !m_pcmFrames || !validRate(fps) || length <= 0)
        return -1;
    qint64 const playbackSamples = m_pcmFrames * SoundData::kRate / m_rate;
    double const samplesPerFrame = double(SoundData::kRate) / fps;
    auto const fits = [&](qint64 offset) {
        qint64 const end = offset + length;
        // A whole source window must fit both the original PCM and the native
        // playback rounding. Do not promise the imported file's fractional tail.
        return double(end) / fps <= double(m_pcmFrames) / m_rate
            && std::llround(double(end) * samplesPerFrame) <= playbackSamples;
    };
    if (!fits(0))
        return -1;
    int lower = 0, upper = std::numeric_limits<int>::max() - length;
    while (lower < upper) {
        int const mid = lower + (upper - lower + 1) / 2;
        if (fits(mid))
            lower = mid;
        else
            upper = mid - 1;
    }
    return lower;
}

quint16 BoardSoundSlipSource::peakAt(qint64 frame) const
{
    auto const* pcm = m_pcm.constData() + frame * m_channels * 2;
    int peak = std::abs(int(qFromLittleEndian<qint16>(pcm)));
    if (m_channels == 2)
        peak = std::max(peak, std::abs(int(qFromLittleEndian<qint16>(pcm + 2))));
    return quint16(peak);
}

QVector<quint16> BoardSoundSlipSource::peaks(int first, int frames, double fps) const
{
    if (m_pcm.isEmpty() || !validRate(fps) || first < 0 || frames < 1 || frames > 64)
        return {};
    auto const boundary = [&](qint64 frame) {
        return std::clamp<qint64>(std::llround(double(frame) * (m_rate / fps)), 0, m_pcmFrames);
    };
    QVector<quint16> result;
    result.reserve(frames);
    qint64 from = boundary(first);
    for (int i = 0; i < frames; ++i) {
        qint64 const end = boundary(qint64(first) + i + 1);
        quint16 peak = 0;
        while (from < end) {
            if (from % peakBlock == 0 && end - from >= peakBlock) {
                peak = std::max(peak, m_peaks[from / peakBlock]);
                from += peakBlock;
            } else {
                peak = std::max(peak, peakAt(from++));
            }
        }
        result.append(peak);
    }
    return result;
}

bool BoardDocument::slipSound(BoardSound const& reviewed, QByteArray const& signature, int sourceOffset)
{
    if (m_path.isEmpty() || m_project.sound != reviewed || reviewed.asset.isEmpty() || signature.size() != 32
        || sourceOffset < 0 || sourceOffset == reviewed.sourceOffset)
        return false;
    auto const source = BoardSoundSlipSource::read(m_project, m_path, false);
    if (!source.issue().isEmpty() || source.signature() != signature)
        return false;
    int const maximum = source.maximumOffset(reviewed.length, m_project.fps);
    if (reviewed.sourceOffset > maximum || sourceOffset > maximum)
        return false;

    auto next = m_project;
    next.sound.sourceOffset = sourceOffset;
    apply(std::move(next), tr("Slip Soundtrack"));
    return true;
}
