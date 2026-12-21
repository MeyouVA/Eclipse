// Eclipse - bounded Storyboard PNGs published together without replacing an existing name.
#include "board/ui/export/BoardPictureRange.h"

#include "board/model/BoardDocument.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/export/BoardClosedPictureArt.h"
#include "board/ui/export/BoardRender.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

#ifdef Q_OS_WIN
#include "board/model/BoardPackedPictureSourceWindows.h"
#include "board/ui/export/BoardLocalPictureSourceWindows.h"
#include "platform/LocalFolderStagingWindows.h"
#endif

namespace {
QString tr(char const* text) { return QCoreApplication::translate("BoardPictureRange", text); }

#ifdef Q_OS_WIN
QJsonObject soundtrackIndex(BoardSoundtrackReference::Plan const& plan)
{
    using Silence = BoardSoundtrackReference::Plan::Silence;
    QString const state = plan.silence == Silence::Muted ? QStringLiteral("muted")
        : plan.silence == Silence::OutsideClip ? QStringLiteral("outside-clip")
        : plan.silence == Silence::AfterSource ? QStringLiteral("after-source") : QStringLiteral("source");
    return {{"file", QStringLiteral("soundtrack.wav")}, {"sampleZeroFrame", plan.firstDisplay},
        {"sampleRate", plan.format.rate}, {"channels", plan.format.channels}, {"bitsPerSample", 16},
        {"sampleFrames", plan.sampleFrames}, {"copiedSampleFrames", plan.copy},
        {"leadSilenceSampleFrames", plan.lead}, {"tailSilenceSampleFrames", plan.tail}, {"state", state}};
}
#endif

qsizetype rowAt(QVector<BoardSpan> const& spans, int frame)
{
    return std::upper_bound(spans.cbegin(), spans.cend(), frame,
        [](int frameNumber, BoardSpan const& row) { return frameNumber < row.start; }) - spans.cbegin() - 1;
}

bool blends(BoardProject const& project, BoardSpan const& span, int frame)
{
    return span.shot > 0 && span.panel == 0
        && frame - span.start + 1 < std::min(span.length, project.shots[span.shot].dissolve);
}
}

namespace board_picture_range {

std::optional<Source> currentSource(BoardDocument const& document)
{
    if (document.isLegacyProject())
        return std::nullopt;
    if (document.packPath().isEmpty()) {
        if (auto const plain = board_review_art::localSource(document.path()))
            return Source{document.path(), plain, {}};
    }
#ifdef Q_OS_WIN
    else if (auto const proof = document.packedPictureProof()) {
        auto const held = BoardPackedPicture::pin(*proof);
        if (held && held->unchanged())
            return Source{proof->workingPath, {}, proof};
    }
#endif
    return std::nullopt;
}

BoardSoundtrackReference::Source inspectSoundtrack(BoardProject const& project, Source const& source)
{
    if (source.plain)
        return BoardSoundtrackReference::inspect(project, source.path);
#ifdef Q_OS_WIN
    if (project.sound.asset.isEmpty())
        return {{}, {}, tr("This storyboard has no soundtrack to export.")};
    if (source.packed && source.packed->audio) {
        auto const held = BoardPackedPicture::pin(*source.packed);
        auto const& member = *source.packed->audio;
        if (held && held->unchanged()) {
            auto const wav = BoardPackedPicture::pinAudio(held->work, project.sound.asset, &member);
            if (wav && wav->unchanged())
                return BoardSoundtrackReference::inspectUnpacked(project, source.path, member.content);
        }
    }
#else
    Q_UNUSED(project);
#endif
    return {{}, {}, tr("The current soundtrack is not the verified local PCM WAV from this open pack.")};
}

qint64 Plan::display(int frame) const
{
    return BoardFrameNumbers::display(displayOffset, frame);
}

QString Plan::fileName(int frame) const
{
    return QStringLiteral("frame_%1.png").arg(display(frame), digits, 10, QLatin1Char('0'));
}

QString Plan::folderName(bool withSoundtrack) const
{
    QString const name = withSoundtrack ? QStringLiteral("Pictures_and_Sound_%1-%2") : QStringLiteral("Pictures_%1-%2");
    return name.arg(display(first), digits, 10, QLatin1Char('0')).arg(display(end - 1), digits, 10, QLatin1Char('0'));
}

std::optional<Plan> plan(BoardProject const& project, QVector<BoardSpan> const& spans,
                         int first, int end, QString& issue)
{
    auto const fail = [&](char const* text) -> std::optional<Plan> { issue = tr(text); return std::nullopt; };
    issue.clear();
    if (spans.isEmpty() || !BoardProject::validFormat(project.width, project.height, project.fps))
        return fail("This storyboard has no supported picture range.");
    int const length = spans.last().start + spans.last().length;
    if (first < 0 || end <= first || end > length)
        return fail("Enter a first and last displayed frame within the storyboard, in forward order.");
    qint64 const pixels = qint64(project.width) * project.height;
    if (pixels > maxPixelsPerFrame || project.width > maxSide || project.height > maxSide)
        return fail("Native-size pictures must be no more than 4096 pixels on either side and 4,194,304 pixels per frame.");
    int const maximum = int(std::min<qint64>(maxFrames, maxTotalPixels / pixels));
    if (end - first > maximum) {
        issue = tr("At this size, choose at most %1 frames. No pictures are resized or skipped.").arg(maximum);
        return std::nullopt;
    }
    qsizetype const firstRow = rowAt(spans, first);
    qsizetype const lastRow = rowAt(spans, end - 1);
    if (firstRow < 0 || lastRow < firstRow)
        return fail("The selected frames no longer identify storyboard panels.");
    if (blends(project, spans[firstRow], first))
        return fail("The first frame still dissolves from a panel outside this range. Include the preceding frame or start after the blend.");
    int const digits = std::max(6, int(QString::number(BoardFrameNumbers::display(project.startFrame, length - 1)).size()));
    return Plan{first, end, firstRow, lastRow, project.startFrame, digits, QSize(project.width, project.height)};
}

QString artworkProblem(BoardProject const& project, QVector<BoardSpan> const& spans, Plan const& range)
{
    qint64 remaining = 96 * 1024 * 1024;
    for (qsizetype row = range.firstRow; row <= range.lastRow; ++row) {
        auto const& span = spans[row];
        auto const& panel = project.shots[span.shot].panels[span.panel];
        qint64 const weight = BoardDocument::panelPickupWeight(panel);
        if (weight < 0 || weight > remaining)
            return tr("Scene %1, panel %2 exceeds the artwork limit. Choose a smaller range.")
                .arg(span.shot + 1).arg(span.panel + 1);
        remaining -= weight;
        if (!board_closed_picture::supported(panel))
            return tr("Scene %1, panel %2 has linked or unsupported artwork. Picture ranges use ordinary vector art and embedded 8-bit images.")
                .arg(span.shot + 1).arg(span.panel + 1);
        int previous = -1;
        for (auto const& key : panel.camera) {
            if (key.frame <= previous || key.frame >= panel.length || !BoardCamera::valid(key.pose))
                return tr("Scene %1, panel %2 has unsupported camera keys.").arg(span.shot + 1).arg(span.panel + 1);
            previous = key.frame;
        }
    }
    return {};
}

Result publish(BoardProject const& project, QVector<BoardSpan> const& spans, Plan const& range,
               Source const& source, QString const& parent,
               std::optional<Soundtrack> const& soundtrack, std::function<bool(int)> const& step, QString& issue)
{
    auto const fail = [&](char const* text) { issue = tr(text); return Result::Failed; };
#ifdef Q_OS_WIN
    namespace Local = local_files_windows;
    issue.clear();
    if (!step(0))
        return Result::Cancelled;
    auto const input = source.plain ? board_local_picture::pinSource(source.path) : std::nullopt;
    auto const packed = source.packed ? BoardPackedPicture::pin(*source.packed) : std::nullopt;
    if (source.packed) {
        if (!packed || !packed->unchanged())
            return fail("The open pack, working copy or lock changed. No picture folder was published.");
    } else if (!input || input->stamp != source.plain) {
        return fail("The source storyboard file changed or is unavailable. Open the picture export again.");
    }

    auto const path = Local::absolute(parent);
    if (!path || path->parts.isEmpty()
        || path->text().size() + 64 + range.fileName(range.first).size() > Local::maxPath)
        return fail("Choose an existing local NTFS folder with room for the picture names.");
    auto const output = Local::directory(*path, FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY);
    if (!output)
        return fail("The destination must be a writable local NTFS folder without links.");
    if (packed && !packed->outside(*output))
        return fail("Choose a parent outside both the packed storyboard folder and its working cache.");
    if (input && std::find(output->ids.cbegin(), output->ids.cend(), input->parent.identity()) != output->ids.cend())
        return fail("Choose a folder outside the source storyboard folder.");
    QString const folder = range.folderName(soundtrack.has_value());
    if (!Local::absent(output->leaf(), folder))
        return fail("That picture folder already exists or is unavailable. Choose another parent folder; nothing is replaced.");

    std::unique_ptr<BoardSoundtrackReference::PinnedWave> wave;
    std::optional<BoardPackedPicture::AudioPin> packedWave;
    if (soundtrack) {
        auto const& audio = soundtrack->plan;
        if (audio.scope.first != range.first || audio.scope.end != range.end || audio.firstDisplay != range.display(range.first)
            || audio.lastDisplay != range.display(range.end - 1))
            return fail("The soundtrack no longer matches the reviewed picture boundaries.");
        if (packed) {
            auto const& expected = source.packed->audio;
            if (!expected || !(packedWave = BoardPackedPicture::pinAudio(packed->work, project.sound.asset, &*expected)))
                return fail("The pack's verified WAV changed or is unavailable. No picture folder was published.");
        }
        wave = BoardSoundtrackReference::PinnedWave::open(project, source.path, soundtrack->source, audio, &issue);
        if (!wave)
            return Result::Failed;
        if (!step(0))
            return Result::Cancelled;
    }

    Local::StagedFolder stage(output->leaf(), QStringLiteral(".eclipse-pictures-"));
    if (!stage.isValid())
        return fail("Could not create a temporary sibling folder. No picture folder was published.");
    BoardRender render(project);
    QJsonArray files;
    qint64 remaining = maxPngBytes;
    qsizetype row = range.firstRow;
    for (int frame = range.first; frame < range.end; ++frame) {
        if (frame != range.first && !step(frame - range.first))
            return Result::Cancelled;
        if (frame >= spans[row].start + spans[row].length)
            ++row;
        auto const& span = spans[row];
        auto picture = render.frame(frame, range.size, Qt::transparent, false);
        if (picture.size() != range.size || picture.format() != QImage::Format_ARGB32_Premultiplied) {
            issue = tr("Could not render frame %1. No picture folder was published.").arg(range.display(frame));
            return Result::Failed;
        }
        picture.setColorSpace(QColorSpace::SRgb);
        QByteArray png;
        QBuffer buffer(&png);
        QImageWriter writer(&buffer, QByteArrayLiteral("png"));
        if (!buffer.open(QIODevice::WriteOnly) || !writer.write(picture) || png.isEmpty()) {
            issue = tr("Could not encode frame %1. No picture folder was published.").arg(range.display(frame));
            return Result::Failed;
        }
        if (png.size() > remaining)
            return fail("The sequence exceeds the 192 MiB PNG limit. Choose a shorter range.");
        remaining -= png.size();
        QString const name = range.fileName(frame);
        if (!stage.addFolderFile(name, png)) {
            issue = tr("Could not write %1. No picture folder was published.").arg(name);
            return Result::Failed;
        }
        files.append(QJsonObject{{"file", name}, {"frame", range.display(frame)}, {"scene", span.shot + 1},
            {"panel", span.panel + 1}, {"panelFrame", frame - span.start + 1}, {"dissolve", blends(project, span, frame)}});
    }
    if (wave) {
        if (!step(range.count()))
            return Result::Cancelled;
        bool cancelled = false;
        bool const wrote = stage.addRootStream(QStringLiteral("soundtrack.wav"), wave->byteCount(), [&](auto const& append) {
            constexpr qsizetype block = 1024 * 1024;
            qsizetype untilProgress = block;
            return wave->write([&](QByteArrayView bytes) {
                while (!bytes.isEmpty()) {
                    if (untilProgress == 0) {
                        if (!step(range.count())) {
                            cancelled = true;
                            return false;
                        }
                        untilProgress = block;
                    }
                    qsizetype const n = std::min(bytes.size(), untilProgress);
                    if (!append(bytes.first(n)))
                        return false;
                    bytes = bytes.sliced(n);
                    untilProgress -= n;
                }
                return true;
            });
        });
        if (cancelled)
            return Result::Cancelled;
        if (!wrote)
            return fail("Could not write the complete aligned soundtrack. No picture folder was published.");
    }
    QJsonObject index{{"format", QStringLiteral("Eclipse Storyboard Picture Range")}, {"version", soundtrack ? 2 : 1},
        {"width", range.size.width()}, {"height", range.size.height()}, {"fps", project.fps},
        {"firstFrame", range.display(range.first)}, {"lastFrame", range.display(range.end - 1)},
        {"frameCount", range.count()}, {"transparent", true}, {"frames", files}};
    if (soundtrack)
        index.insert(QStringLiteral("soundtrack"), soundtrackIndex(soundtrack->plan));
    auto const bytes = QJsonDocument(index).toJson(QJsonDocument::Compact);
    if (bytes.isEmpty() || bytes.size() > 32 * 1024 || !stage.addFolderFile(QStringLiteral("picture-range.json"), bytes))
        return fail("Could not write the picture range index. No picture folder was published.");
    if (!step(range.count() + (wave ? 1 : 0)))
        return Result::Cancelled;
    if ((wave && !wave->sourceUnchanged()) || (packedWave && !packedWave->unchanged()))
        return fail("The soundtrack changed during export. No picture folder was published.");
    if (packed && !packed->unchanged())
        return fail("The open pack, working copy or lock changed. No picture folder was published.");
    if (input) {
        auto const latest = Local::inspect(input->handle, false);
        if (!latest || board_local_picture::sourceStamp(source.path, *latest) != source.plain)
            return fail("The source storyboard file changed. No picture folder was published.");
    }
    if (!Local::inspect(output->leaf(), true) || !stage.publish(output->leaf(), folder))
        return fail("Could not publish the picture folder. Existing files were not replaced.");
    return Result::Published;
#else
    Q_UNUSED(project);
    Q_UNUSED(spans);
    Q_UNUSED(range);
    Q_UNUSED(source);
    Q_UNUSED(parent);
    Q_UNUSED(soundtrack);
    Q_UNUSED(step);
    return fail("Picture ranges currently require a local Windows NTFS folder.");
#endif
}
} // namespace board_picture_range