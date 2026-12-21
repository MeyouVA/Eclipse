// Eclipse - closed, bounded review imagery and atomic publication of a new local HTML file.
#include "board/ui/export/BoardReviewIllustrations.h"

#include "board/model/BoardDocument.h"
#include "board/ui/export/BoardRender.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <utility>

#ifdef Q_OS_WIN
#include "platform/LocalFilesWindows.h"
#endif

namespace {
QString tr(char const* text)
{
    return QCoreApplication::translate("BoardReviewSheet", text);
}

bool safeNumber(double value)
{
    return std::isfinite(value) && std::abs(value) <= 1000000.0;
}

bool safePoint(QPointF const& point)
{
    return safeNumber(point.x()) && safeNumber(point.y());
}

bool safePolygon(QPolygonF const& polygon)
{
    return std::all_of(polygon.cbegin(), polygon.cend(), safePoint);
}

bool safeStroke(Stroke const& stroke)
{
    if (stroke.texture || !safeNumber(stroke.width) || !safeNumber(stroke.unpaintedWidth)
        || !safePoint(stroke.gradFrom) || !safePoint(stroke.gradTo))
        return false;
    return std::all_of(stroke.points.cbegin(), stroke.points.cend(), [](StrokePoint const& at) {
        return safePoint(at.pos) && (!at.handles || (safePoint(at.in) && safePoint(at.out)))
            && safeNumber(at.pressure) && safeNumber(at.opacity) && safeNumber(at.lean);
    }) && std::all_of(stroke.thickness.cbegin(), stroke.thickness.cend(), [](ThicknessPoint const& key) {
        return safeNumber(key.at) && safeNumber(key.left) && safeNumber(key.right);
    });
}

bool safeArtwork(BoardPanel const& panel)
{
    if (!BoardDocument::canPickUpPanel(panel))
        return false;
    for (auto const& layer : panel.layers) {
        auto const& drawing = layer.drawing;
        if (!drawing.rig.isEmpty())
            return false;
        for (auto const& picture : drawing.pictures) {
            auto const& image = picture.image;
            auto const pixels = image.pixelFormat();
            auto const t = picture.placement;
            if (picture.ownProfile || !picture.colourSpace.isEmpty() || image.depth() > 32
                || image.format() == QImage::Format_Grayscale16
                || std::max({pixels.redSize(), pixels.greenSize(), pixels.blueSize(), pixels.alphaSize()}) > 8
                || (image.colorSpace().isValid() && image.colorSpace() != QColorSpace(QColorSpace::SRgb))
                || !t.isAffine() || !safeNumber(t.m11()) || !safeNumber(t.m12()) || !safeNumber(t.m21()) || !safeNumber(t.m22())
                || !safeNumber(t.dx()) || !safeNumber(t.dy())
                || !std::all_of(picture.clip.cbegin(), picture.clip.cend(), safePolygon))
                return false;
        }
        for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
            auto const& strokes = drawing.strokesOf(sheet);
            auto const& fills = drawing.fillsOf(sheet);
            if (!std::all_of(strokes.cbegin(), strokes.cend(), safeStroke))
                return false;
            for (auto const& fill : fills)
                if (fill.texture || !safePoint(fill.gradFrom) || !safePoint(fill.gradTo)
                    || !std::all_of(fill.outlines.cbegin(), fill.outlines.cend(), safePolygon)
                    || !std::all_of(fill.contours.cbegin(), fill.contours.cend(), safeStroke))
                    return false;
        }
    }
    return true;
}

bool blended(BoardProject const& project, BoardSpan const& span)
{
    // At the first local frame BoardRender blends only if the effective incoming fade exceeds one frame.
    return span.shot > 0 && span.panel == 0 && std::min(span.length, project.shots[span.shot].dissolve) > 1;
}

#ifdef Q_OS_WIN
namespace Local = local_files_windows;

struct PinnedSource {
    Local::Directory parent;
    Local::Handle handle;
    board_review_art::Source stamp;
};

std::optional<PinnedSource> pinSource(QString const& filename)
{
    auto path = Local::absolute(filename);
    if (!path || path->parts.isEmpty() || !path->parts.last().endsWith(u".ecb", Qt::CaseInsensitive))
        return std::nullopt;
    QString const leaf = path->parts.takeLast();
    auto directory = Local::directory(*path);
    if (!directory)
        return std::nullopt;
    auto file = Local::openAt(directory->leaf(), leaf, false, 0);
    auto const info = Local::inspect(file, false);
    if (!info)
        return std::nullopt;
    return PinnedSource{std::move(*directory), std::move(file),
        {filename, info->id.volume, info->id.index, info->size, info->changed, info->written}};
}

struct Temporary {
    Local::Handle file;
    bool published = false;
    ~Temporary()
    {
        if (!published && file) {
            FILE_DISPOSITION_INFO discard{TRUE};
            SetFileInformationByHandle(file.ptr, FileDispositionInfo, &discard, sizeof discard);
        }
    }
};
#endif
} // namespace

namespace board_review_art {

std::optional<Source> localSource(QString const& path)
{
#ifdef Q_OS_WIN
    if (auto pinned = pinSource(path))
        return pinned->stamp;
#else
    Q_UNUSED(path);
#endif
    return std::nullopt;
}

QSize imageSize(BoardProject const& project)
{
    if (!BoardProject::validFormat(project.width, project.height, project.fps))
        return {};
    QSize size(project.width, project.height);
    if (size.width() > 720 || size.height() > 480)
        size.scale(QSize(720, 480), Qt::KeepAspectRatio);
    return size.expandedTo(QSize(1, 1));
}

QString scopeProblem(BoardProject const& project, QVector<BoardSpan> const& spans, qsizetype first, qsizetype end)
{
    if (first < 0 || end > spans.size() || first >= end || imageSize(project).isEmpty())
        return tr("The storyboard has no supported picture range.");
    if (end - first > maxPanels)
        return tr("Illustrated sheets support at most %1 panels. Choose a smaller scope.").arg(maxPanels);
    auto const& at = spans[first];
    if (blended(project, at))
        return tr("This scope starts on a dissolve that uses a panel outside it. Choose a scope that includes both panels.");
    return {};
}

QVector<Still> capture(BoardProject const& project, QVector<BoardSpan> const& spans, qsizetype first, qsizetype end, QString& error)
{
    error = scopeProblem(project, spans, first, end);
    if (!error.isEmpty())
        return {};
    // Bound the inputs as well as the encoded output. Nothing goes through a linked media reader.
    qint64 working = 96 * 1024 * 1024;
    qsizetype text = 512 * 1024;
    auto const charge = [&](QString const& value) {
        if (value.size() > text)
            return false;
        text -= value.size();
        return true;
    };
    if (!charge(project.name) || !charge(project.title) || !charge(project.subtitle)) {
        error = tr("There is too much text for a bounded illustrated sheet.");
        return {};
    }
    for (qsizetype i = first; i < end; ++i) {
        auto const& span = spans[i];
        auto const& scene = project.shots[span.shot];
        auto const& panel = scene.panels[span.panel];
        if (!charge(scene.name) || !charge(panel.name)
            || !std::all_of(panel.captions.cbegin(), panel.captions.cend(), [&](auto const& caption) {
                return charge(caption.field) && charge(caption.text);
            })) {
            error = tr("There is too much text for a bounded illustrated sheet.");
            return {};
        }
        // The sheet writes each configured caption heading at most once per panel.
        for (auto const& field : project.captionFields)
            if (!charge(field)) {
                error = tr("There is too much text for a bounded illustrated sheet.");
                return {};
            }
        qint64 const weight = BoardDocument::panelPickupWeight(panel);
        if (weight < 0 || weight > working) {
            error = tr("Scene %1, panel %2 exceeds the temporary artwork limit. Choose a smaller scope.")
                .arg(span.shot + 1).arg(span.panel + 1);
            return {};
        }
        working -= weight;
        if (!safeArtwork(panel)
            || !std::all_of(panel.camera.cbegin(), panel.camera.cend(), [](BoardCameraKey const& key) { return BoardCamera::valid(key.pose); })) {
            error = tr("Scene %1, panel %2 has linked or unsupported artwork. Illustrated sheets support ordinary local vector art and embedded 8-bit pictures.")
                .arg(span.shot + 1).arg(span.panel + 1);
            return {};
        }
    }

    QVector<Still> frames;
    frames.reserve(end - first);
    BoardRender render(project);
    QSize const size = imageSize(project);
    qsizetype remaining = maxPayload;
    for (qsizetype i = first; i < end; ++i) {
        auto const& span = spans[i];
        auto const picture = render.frame(span.start, size, Qt::transparent, false);
        QByteArray png;
        QBuffer device(&png);
        if (picture.size() != size || picture.format() != QImage::Format_ARGB32_Premultiplied
            || !device.open(QIODevice::WriteOnly) || !picture.save(&device, "PNG") || png.isEmpty()) {
            error = tr("Could not capture the first frame of scene %1, panel %2. Nothing was exported.")
                .arg(span.shot + 1).arg(span.panel + 1);
            return {};
        }
        qsizetype const encoded = 4 * ((png.size() + 2) / 3);
        if (encoded > remaining) {
            error = tr("The embedded PNGs exceed the 24 MiB limit. Choose a smaller scope.");
            return {};
        }
        remaining -= encoded;
        frames.append({png.toBase64(), size, blended(project, span)});
    }
    return frames;
}

bool publishNew(QString const& filename, QByteArrayView html, Source const& source, std::function<bool()> const& current, QString& error)
{
    auto const fail = [&](char const* text) { error = tr(text); return false; };
#ifdef Q_OS_WIN
    if (html.isEmpty() || html.size() > maxSheet)
        return fail("The illustrated sheet exceeds its file limit. Nothing was exported.");
    if (!current())
        return false;
    auto input = pinSource(source.path);
    if (!input || input->stamp != source)
        return fail("The source storyboard file changed or is unavailable. Close and reopen the review export.");
    auto path = Local::absolute(filename);
    if (!path || path->parts.size() < 2 || !path->parts.last().endsWith(u".html", Qt::CaseInsensitive))
        return fail("Choose a new .html file in an existing local Windows NTFS folder.");
    QString const leaf = path->parts.takeLast();
    auto destination = Local::directory(*path, FILE_TRAVERSE | FILE_ADD_FILE);
    if (!destination)
        return fail("The destination must be an existing writable local NTFS folder without links.");
    if (!Local::absent(destination->leaf(), leaf))
        return fail("That name is not available. Illustrated sheets never replace existing files.");

    QString const name = QStringLiteral(".eclipse-reviewed-") + QUuid::createUuid().toString(QUuid::Id128);
    Temporary stage{Local::openAt(destination->leaf(), name, false, DELETE | FILE_WRITE_DATA, 0, FILE_CREATE)};
    DWORD actual = 0;
    if (!Local::inspect(stage.file, false)
        || !WriteFile(stage.file.ptr, html.data(), DWORD(html.size()), &actual, nullptr)
        || actual != DWORD(html.size()) || !FlushFileBuffers(stage.file.ptr))
        return fail("Could not write the illustrated sheet. No file was published.");
    auto const completed = Local::inspect(stage.file, false);
    if (!completed || completed->size != quint64(html.size()) || !Local::inspect(destination->leaf(), true))
        return fail("Could not verify the new illustrated sheet. No file was published.");
    if (!current())
        return false;
    stage.published = Local::renameNewAt(stage.file, destination->leaf(), leaf);
    if (!stage.published)
        return fail("Could not publish the new illustrated sheet. Existing files were not replaced.");
    return true;
#else
    Q_UNUSED(filename);
    Q_UNUSED(html);
    Q_UNUSED(source);
    Q_UNUSED(current);
    return fail("Illustrated review sheets currently require a local Windows NTFS folder.");
#endif
}

} // namespace board_review_art
