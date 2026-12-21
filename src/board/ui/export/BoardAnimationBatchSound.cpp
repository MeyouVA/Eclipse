#include "board/ui/export/BoardAnimationBatch.h"
#include "board/ui/export/BoardExportFiles.h"
#include "board/model/BoardProject.h"
#include "audio/sound/Sound.h"

#include <algorithm>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>

namespace {
QString tr(char const* message)
{
    return QCoreApplication::translate("BoardExport", message);
}

QByteArray digest(QString const& path, qint64 bytes, QFile* copy = nullptr)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() != bytes)
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (qint64 left = bytes; left > 0;) {
        qint64 const count = std::min<qint64>(left, 1024 * 1024);
        QByteArray const chunk = file.read(count);
        if (chunk.size() != count || (copy && copy->write(chunk) != count))
            return {};
        hash.addData(chunk);
        left -= count;
    }
    return file.atEnd() && (!copy || copy->flush()) ? hash.result() : QByteArray{};
}

bool regularFile(QString const& path)
{
    QFileInfo const info(path);
    return info.isFile() && !info.isSymLink() && !info.isJunction() && info.size() > 0;
}

qint64 portableWavFrames(QString const& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    auto const u16 = [](QByteArray const& bytes, qsizetype offset) {
        return qFromLittleEndian<quint16>(bytes.constData() + offset);
    };
    auto const u32 = [](QByteArray const& bytes, qsizetype offset) {
        return qFromLittleEndian<quint32>(bytes.constData() + offset);
    };
    QByteArray const riff = file.read(12);
    qint64 const size = file.size();
    if (riff.size() != 12 || riff.first(4) != "RIFF" || riff.mid(8) != "WAVE" || qint64(u32(riff, 4)) + 8 != size)
        return 0;
    int rate = 0;
    int align = 0;
    qint64 pcm = 0;
    while (file.pos() < size) {
        QByteArray const chunk = file.read(8);
        if (chunk.size() != 8)
            return 0;
        qint64 const bytes = u32(chunk, 4);
        qint64 const next = file.pos() + bytes + (bytes & 1);
        if (next > size)
            return 0;
        if (chunk.startsWith("fmt ")) {
            if (rate || bytes < 16)
                return 0;
            QByteArray const header = file.read(16);
            if (header.size() != 16 || u16(header, 0) != 1 || u16(header, 14) != 16)
                return 0;
            int const channels = u16(header, 2);
            auto const sampleRate = u32(header, 4);
            if (channels < 1 || channels > 2 || sampleRate < 8000 || sampleRate > 192000)
                return 0;
            rate = int(sampleRate);
            align = channels * 2;
            if (u16(header, 12) != align || qint64(u32(header, 8)) != qint64(rate) * align)
                return 0;
        } else if (chunk.startsWith("data")) {
            if (pcm || !bytes)
                return 0;
            pcm = bytes;
        }
        if (!file.seek(next))
            return 0;
    }
    if (!rate || !pcm || pcm % align)
        return 0;
    // The native audio reader first floors the length at its ordinary playback sample rate.
    return (pcm / align) * SoundData::kRate / rate;
}
}

namespace BoardExport::AnimationBatch {

bool LocalSound::unchanged() const
{
    if (source.isEmpty())
        return true;
    QFileInfo const audioFolder(QFileInfo(source).absolutePath());
    return regularFile(source) && !audioFolder.isSymLink() && !audioFolder.isJunction() && digest(source, bytes) == signature;
}

bool copyPortableSound(BoardProject const& project, QString const& projectFile, QDir const& staging,
                       int copies, LocalSound& sound, QString* error)
{
    if (!copies)
        return true;
    QString const asset = project.sound.asset;
    QString const original = project.audioPath(projectFile);
    QFileInfo const info(original);
    QFileInfo const audioFolder(info.absolutePath());
    if (asset.isEmpty() || info.fileName() != asset || asset.contains(u':') || !regularFile(original)
        || audioFolder.isSymLink() || audioFolder.isJunction())
        return fail(error, tr("The required storyboard soundtrack is missing or is not a regular project audio file."));
    if (info.suffix().compare(QLatin1String("wav"), Qt::CaseInsensitive) != 0)
        return fail(error, tr("Scene batches support 16-bit PCM WAV soundtracks. Use a supported WAV before exporting this range."));
    constexpr qint64 budget = 512 * 1024 * 1024;
    if (info.size() > budget / (qint64(copies) + 1))
        return fail(error, tr("The full soundtrack copies would make this batch too large. Export a shorter range."));
    QDir const temporaryParent(QFileInfo(staging.absolutePath()).absolutePath());
    QString const audio = temporaryParent.filePath(QStringLiteral("batch-audio"));
    if (!QDir().mkdir(audio) || !QDir(audio).mkdir(QStringLiteral("audio")))
        return fail(error, tr("Could not prepare the soundtrack in the temporary batch folder."));
    QString const copy = QDir(audio).filePath(QStringLiteral("audio/") + asset);
    qint64 const size = info.size();
    QFile staged(copy);
    if (!staged.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(error, tr("Could not prepare a local copy of the storyboard soundtrack."));
    QByteArray const signature = digest(original, size, &staged);
    staged.close();
    if (signature.isEmpty() || staged.error() != QFileDevice::NoError || QFileInfo(copy).size() != size)
        return fail(error, tr("Could not make a complete local copy of the storyboard soundtrack."));
    qint64 const playbackFrames = portableWavFrames(copy);
    if (!playbackFrames)
        return fail(error, tr("The soundtrack is not a complete mono or stereo 16-bit PCM WAV file."));
    sound = {original, QDir(audio).filePath(QStringLiteral("source.ecb")), signature, playbackFrames, size};
    return true;
}

}
