#include "board/model/BoardProjectJson.h"
#include "board/model/BoardProject.h"
#include "board/model/BoardReviewExchange.h"
#include "board/model/BoardReviewNote.h"
#include "model/scene/SceneReadParts.h"
#include "model/scene/SceneWriteParts.h"
#include "render/images/ImageFiles.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <cmath>
#include <cstring>
#include <limits>

namespace {
using ReviewStatus = BoardPanel::ReviewStatus;

QString reviewMark(ReviewStatus status)
{
    switch (status) {
    case ReviewStatus::NeedsRevision: return QStringLiteral("needs-revision");
    case ReviewStatus::ReadyForReview: return QStringLiteral("ready-for-review");
    case ReviewStatus::Approved: return QStringLiteral("approved");
    case ReviewStatus::NotMarked: return {};
    }
    return {};
}

ReviewStatus readReviewMark(QJsonValue const& value)
{
    auto const mark = value.toString();
    if (mark == QLatin1String("needs-revision"))
        return ReviewStatus::NeedsRevision;
    if (mark == QLatin1String("ready-for-review"))
        return ReviewStatus::ReadyForReview;
    if (mark == QLatin1String("approved"))
        return ReviewStatus::Approved;
    // Unknown optional review data must not prevent opening the artwork,
    // or imply that the panel was approved.
    return ReviewStatus::NotMarked;
}

bool readCues(QJsonValue const& value, BoardPanel& panel, BoardReviewCues::Budget& budget)
{
    if (value.isUndefined())
        return true;
    if (!value.isArray())
        return false;
    auto const rows = value.toArray();
    if (rows.size() > BoardReviewCues::maxPerPanel)
        return false;
    QVector<BoardReviewCue> cues;
    for (auto const& row : rows) {
        auto const item = row.toObject();
        if (item.size() != 2 || !item["frame"].isDouble() || !item["text"].isString())
            return false;
        cues.append({item["frame"].toInt(-1), item["text"].toString()});
    }
    auto canonical = BoardReviewCues::canonical(cues);
    if (!canonical || !budget.add(*canonical))
        return false;
    panel.reviewCues = std::move(*canonical);
    return true;
}

bool writeCues(BoardPanel const& panel, QJsonObject& json, BoardReviewCues::Budget& budget)
{
    if (panel.reviewCues.isEmpty())
        return true;
    auto const canonical = BoardReviewCues::canonical(panel.reviewCues);
    if (!canonical || !budget.add(*canonical))
        return false;
    QJsonArray cues;
    for (auto const& cue : *canonical)
        cues.append(QJsonObject{{"frame", cue.frame}, {"text", cue.text}});
    json["reviewCues"] = cues;
    return true;
}

bool readCamera(QJsonValue const& value, BoardPanel& panel)
{
    if (value.isUndefined())
        return true;
    if (!value.isArray())
        return false;
    double const missing = std::numeric_limits<double>::quiet_NaN();
    int previous = -1;
    for (auto const& entry : value.toArray()) {
        auto const key = entry.toObject();
        int const frame = key["frame"].toInt(-1);
        BoardCameraPose const pose{{key["x"].toDouble(missing), key["y"].toDouble(missing)},
                                   key["zoom"].toDouble(missing), key["rotation"].toDouble(missing)};
        if (frame <= previous || frame >= panel.length || !BoardCamera::valid(pose))
            return false;
        panel.camera.push_back({frame, pose});
        previous = frame;
    }
    return true;
}

bool writeCamera(BoardPanel const& panel, QJsonObject& json)
{
    QJsonArray camera;
    int previous = -1;
    for (auto const& key : panel.camera) {
        if (key.frame <= previous || key.frame >= panel.length || !BoardCamera::valid(key.pose))
            return false;
        camera.append(QJsonObject{{"frame", key.frame}, {"x", key.pose.offset.x()}, {"y", key.pose.offset.y()},
                                  {"zoom", key.pose.zoom}, {"rotation", key.pose.rotation}});
        previous = key.frame;
    }
    if (!camera.isEmpty())
        json["camera"] = camera;
    return true;
}

bool fail(QString* error, char const* message)
{
    if (error)
        *error = QCoreApplication::translate("BoardProject", message);
    return false;
}

bool validTimeline(QJsonObject const& board)
{
    if (!board["shots"].isArray() || !board["captionFields"].isArray())
        return false;
    auto const shots = board["shots"].toArray();
    auto const fields = board["captionFields"].toArray();
    if (shots.isEmpty() || shots.size() > 50000 || fields.size() > 128)
        return false;
    QSet<QString> captionNames;
    for (auto const& value : fields) {
        QString const name = value.toString().trimmed().toCaseFolded();
        if (name.isEmpty() || name.size() > 128 || captionNames.contains(name))
            return false;
        captionNames.insert(name);
    }
    qint64 frames = 0;
    qsizetype panels = 0;
    for (auto const& value : shots) {
        auto const shot = value.toObject();
        auto const shotPanels = shot["panels"].toArray();
        if (shot["name"].toString().trimmed().isEmpty() || shotPanels.isEmpty())
            return false;
        for (auto const& panelValue : shotPanels) {
            auto const panel = panelValue.toObject();
            int const length = panel["length"].toInt();
            if (length < 1 || length > 1000000 || ++panels > 50000)
                return false;
            frames += length;
            if (frames > std::numeric_limits<int>::max())
                return false;
            if (panel.contains("captions") && !panel["captions"].isArray())
                return false;
            QSet<QString> used;
            for (auto const& captionValue : panel["captions"].toArray()) {
                auto const caption = captionValue.toObject();
                QString const field = caption["field"].toString().trimmed().toCaseFolded();
                if (!captionNames.contains(field) || used.contains(field) || !caption["text"].isString())
                    return false;
                used.insert(field);
            }
        }
    }
    return true;
}

bool readImages(QJsonValue const& value, QHash<QString, QImage>& images)
{
    if (value.isUndefined())
        return true;
    if (!value.isObject())
        return false;
    auto const stored = value.toObject();
    qint64 decodedBytes = 0;
    for (auto it = stored.begin(); it != stored.end(); ++it) {
        auto const bytes = QByteArray::fromBase64Encoding(it.value().toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!bytes || (!bytes.decoded.startsWith("\x89PNG\r\n\x1a\n")
                       && !bytes.decoded.startsWith(QByteArray("II*\0", 4))
                       && !bytes.decoded.startsWith(QByteArray("MM\0*", 4))))
            return false;
        QImage const image = ImageFiles::decodeEmbedded(bytes.decoded);
        decodedBytes += image.sizeInBytes();
        if (image.isNull() || decodedBytes > BoardProjectJson::maxEmbeddedImagesBytes)
            return false;
        scene_write::rememberPng(image, bytes.decoded);
        images.insert(it.key(), image);
    }
    return true;
}

bool readLayer(QJsonObject const& json, QHash<QString, QImage> const& images, BoardLayer& layer)
{
    auto const kind = json["kind"].toString();
    auto const drawing = json["drawing"].toObject();
    layer.name = json["name"].toString();
    if (layer.name.trimmed().isEmpty() || (kind != QLatin1String("vector") && kind != QLatin1String("bitmap"))
        || !json["drawing"].isObject() || !drawing["model"].toString().isEmpty())
        return false;
    for (auto const& value : drawing["pictures"].toArray()) {
        auto const picture = value.toObject();
        if (picture["linked"].toBool() || !images.contains(picture["image"].toString()))
            return false;
    }
    layer.kind = kind == QLatin1String("bitmap") ? BoardLayer::Kind::Bitmap : BoardLayer::Kind::Vector;
    layer.visible = json["visible"].toBool(true);
    layer.locked = json["locked"].toBool(false);
    layer.drawing = scene_read::drawingFromJson(drawing, {}, images);
    return BoardProjectJson::supportedDrawing(layer.drawing);
}

bool validLibraryName(QString const& name, QSet<QString>& names)
{
    QString const key = name.toCaseFolded();
    if (name.isEmpty() || name != name.trimmed() || name.size() > BoardProject::maxLibraryName || names.contains(key))
        return false;
    names.insert(key);
    return true;
}

QByteArray cleanPng(QImage const& image)
{
    // A cut copy must not re-save the original cached image bytes, text chunks,
    // or profile payload. Keep the pixels, not the provenance of an imported file.
    if (image.devicePixelRatio() != 1.0)
        return {};
    switch (image.format()) {
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
    case QImage::Format_RGB32:
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
    case QImage::Format_RGBX8888:
    case QImage::Format_RGB888:
    case QImage::Format_Grayscale8:
        break;
    default:
        return {};
    }
    QColorSpace const srgb(QColorSpace::SRgb);
    if (image.colorSpace().isValid() && image.colorSpace() != srgb)
        return {};
    QImage clean(image.size(), image.format());
    if (clean.isNull())
        return {};
    qsizetype const rowBytes = qsizetype(image.width()) * image.depth() / 8;
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(clean.scanLine(y), image.constScanLine(y), size_t(rowBytes));
    if (image.colorSpace().isValid())
        clean.setColorSpace(srgb);
    QByteArray const bytes = ImageFiles::encodeEmbedded(clean);
    // Decode only our own bounded PNG. Never fall back to an asset/file decoder.
    auto const decoded = QImage::fromData(bytes, "PNG");
    if (decoded.size() != image.size() || decoded.colorSpace() != image.colorSpace()
        || decoded.convertToFormat(image.format()) != image)
        return {};
    return bytes;
}
}

bool BoardProjectJson::supportedDrawing(Drawing const& drawing)
{
    if (!drawing.model.isEmpty())
        return false;
    for (Picture const& picture : drawing.pictures)
        if (picture.linked || picture.image.isNull() || picture.image.sizeInBytes() > maxEmbeddedImageBytes)
            return false;
    return true;
}

bool BoardProjectJson::validSoundAsset(QString const& asset)
{
    static QRegularExpression const assetPattern(QStringLiteral("\\A[0-9a-f]{32}(?:\\.[A-Za-z0-9]{1,12})?\\z"));
    return assetPattern.match(asset).hasMatch();
}

bool BoardProjectJson::validSound(BoardSound const& sound)
{
    if (sound.asset.isEmpty())
        return sound == BoardSound{};
    return validSoundAsset(sound.asset) && !sound.name.trimmed().isEmpty() && sound.name.size() <= 256
        && sound.start >= 0 && sound.sourceOffset >= 0 && sound.length > 0
        && qint64(std::max(sound.start, sound.sourceOffset)) + sound.length <= std::numeric_limits<int>::max();
}

bool BoardProjectJson::encode(BoardProject const& project, QJsonObject& json, QString* error, ImageEncoding pictures)
{
    if (!validSound(project.sound))
        return fail(error, "The sound track is invalid.");
    bool const reviewIds = BoardReviewExchange::validId(project.reviewExchangeId);
    if (reviewIds)
        json["reviewExchangeId"] = project.reviewExchangeId;
    if (!project.sound.asset.isEmpty()) {
        auto const& sound = project.sound;
        QJsonObject stored{{"asset", sound.asset}, {"name", sound.name}, {"start", sound.start},
                           {"length", sound.length}, {"muted", sound.muted}};
        if (sound.sourceOffset != 0)
            stored["sourceOffset"] = sound.sourceOffset;
        json["sound"] = stored;
    }
    QJsonObject content = project.timeline().toJson();
    if (!validTimeline(content))
        return fail(error, "Invalid scenes, panels or captions.");
    auto shots = content["shots"].toArray();
    QJsonObject images;
    QHash<qint64, QString> imageKeys;
    QSet<qint64> countedImages;
    qint64 imageBytes = 0;
    auto encodeLayer = [&](BoardLayer const& layer, QJsonArray& layers) {
        if (layer.name.trimmed().isEmpty() || !supportedDrawing(layer.drawing))
            return fail(error, "A layer has an invalid name or unsupported artwork.");
        for (Picture const& picture : layer.drawing.pictures) {
            qint64 const key = picture.image.cacheKey();
            if (!countedImages.contains(key)) {
                countedImages.insert(key);
                imageBytes += picture.image.sizeInBytes();
                if (imageBytes > maxEmbeddedImagesBytes)
                    return fail(error, "The embedded layer images are too large.");
                if (pictures == ImageEncoding::CleanPng) {
                    auto const png = cleanPng(picture.image);
                    if (png.isEmpty())
                        return fail(error, "A layer image could not be copied losslessly as an ordinary 8-bit PNG.");
                    // Pre-seed this encode only. Leave the native cached image bytes untouched.
                    QString const id = QString::number(imageKeys.size() + 1);
                    imageKeys.insert(key, id);
                    images[id] = QString::fromLatin1(png.toBase64());
                }
            }
        }
        layers.append(QJsonObject{{"name", layer.name}, {"visible", layer.visible}, {"locked", layer.locked},
            {"kind", layer.kind == BoardLayer::Kind::Bitmap ? "bitmap" : "vector"},
            {"drawing", scene_write::drawingToJson(layer.drawing, {}, images, imageKeys)}});
        return true;
    };
    if (project.library.size() > BoardProject::maxLibraryItems)
        return fail(error, "The project library has too many items.");
    QSet<QString> names;
    QJsonArray library;
    for (auto const& item : project.library) {
        if (!validLibraryName(item.name, names) || !item.visible || item.locked)
            return fail(error, "The project library contains an invalid item.");
        if (!encodeLayer(item, library))
            return false;
    }
    if (!library.isEmpty())
        json["library"] = library;
    qsizetype reviewNoteUnits = 0;
    BoardReviewCues::Budget cueBudget;
    for (qsizetype s = 0; s < shots.size(); ++s) {
        auto shot = shots[s].toObject();
        if (project.shots[s].namesLocked)
            shot["namesLocked"] = true;
        auto panels = shot["panels"].toArray();
        for (qsizetype p = 0; p < panels.size(); ++p) {
            auto panel = panels[p].toObject();
            QJsonArray layers;
            for (BoardLayer const& layer : project.shots[s].panels[p].layers)
                if (!encodeLayer(layer, layers))
                    return false;
            panel["layers"] = layers;
            if (reviewIds && BoardReviewExchange::validId(project.shots[s].panels[p].reviewExchangeId))
                panel["reviewExchangeId"] = project.shots[s].panels[p].reviewExchangeId;
            if (QString const mark = reviewMark(project.shots[s].panels[p].reviewStatus); !mark.isEmpty())
                panel["reviewStatus"] = mark;
            if (auto const& text = project.shots[s].panels[p].reviewNote; !text.isEmpty()) {
                auto const note = BoardReviewNote::fromText(text);
                if (!note)
                    return fail(error, "A panel contains an invalid or oversized private review note.");
                reviewNoteUnits += note->size();
                if (reviewNoteUnits > BoardReviewNote::maxBoardUnits)
                    return fail(error, "This storyboard contains too much private review note text.");
                if (!note->isEmpty())
                    panel["reviewNote"] = *note;
            }
            if (!writeCues(project.shots[s].panels[p], panel, cueBudget))
                return fail(error, "A panel contains invalid frame cues, or the storyboard cue limit was exceeded.");
            if (!writeCamera(project.shots[s].panels[p], panel))
                return fail(error, "A panel contains an invalid camera key.");
            panels[p] = panel;
        }
        shot["panels"] = panels;
        shots[s] = shot;
    }
    for (auto it = images.begin(); it != images.end(); ++it)
        if (it.value().toString().isEmpty())
            return fail(error, "Could not encode a layer image.");
    content["shots"] = shots;
    json["content"] = content;
    if (!images.isEmpty())
        json["images"] = images;
    return true;
}

bool BoardProjectJson::decode(QJsonObject const& json, BoardProject& project, QString* error)
{
    QString const reviewId = json["reviewExchangeId"].toString();
    project.reviewExchangeId = BoardReviewExchange::validId(reviewId) ? reviewId : QString();
    if (json.contains("sound")) {
        auto const audio = json["sound"].toObject();
        project.sound = {audio["asset"].toString(), audio["name"].toString(),
                         audio["start"].toInt(-1), audio["length"].toInt(-1), audio["muted"].toBool(false),
                         audio.contains("sourceOffset") ? audio["sourceOffset"].toInt(-1) : 0};
        if (!validSound(project.sound))
            return fail(error, "The sound track is invalid.");
    }
    if (!json.contains("content")) {
        if (json.contains("images") || json.contains("library"))
            return fail(error, "Project content is missing.");
        project.shots = {{QStringLiteral("1"), {}, {}, {BoardProject::blankPanel(int(std::lround(project.fps)))}}};
        return true;
    }
    auto const content = json["content"].toObject();
    if (!validTimeline(content))
        return fail(error, "Invalid scenes, panels or captions.");
    QHash<QString, QImage> images;
    if (!readImages(json["images"], images))
        return fail(error, "The embedded layer images are invalid or too large.");
    if (json.contains("library")) {
        auto const library = json["library"].toArray();
        if (!json["library"].isArray() || library.size() > BoardProject::maxLibraryItems)
            return fail(error, "The project has an invalid library.");
        QSet<QString> names;
        for (auto const& value : library) {
            BoardLayer item;
            if (!readLayer(value.toObject(), images, item) || !validLibraryName(item.name, names) || !item.visible || item.locked)
                return fail(error, "The project library contains an invalid item.");
            project.library.push_back(std::move(item));
        }
    }

    Storyboard const timing = Storyboard::fromJson(content);
    auto const shots = content["shots"].toArray();
    qsizetype reviewNoteUnits = 0;
    BoardReviewCues::Budget cueBudget;
    for (qsizetype s = 0; s < shots.size(); ++s) {
        auto const& timed = timing.shots[s];
        BoardShot shot{timed.name, timed.sequence, timed.act, {}};
        auto const stored = shots[s].toObject();
        if (stored.contains("namesLocked") && !stored["namesLocked"].isBool())
            return fail(error, "A scene has an invalid name lock.");
        shot.namesLocked = stored["namesLocked"].toBool(false);
        if (timed.transition == QLatin1String("Dissolve"))
            shot.dissolve = std::clamp(timed.transitionLength, 0, 1000000);
        auto const panels = stored["panels"].toArray();
        for (qsizetype p = 0; p < panels.size(); ++p) {
            BoardPanel panel;
            static_cast<Storyboard::Panel&>(panel) = timed.panels[p];
            auto const panelObject = panels[p].toObject();
            panel.reviewStatus = readReviewMark(panelObject["reviewStatus"]);
            if (auto const storedNote = panelObject["reviewNote"]; !storedNote.isUndefined()) {
                auto note = storedNote.isString() ? BoardReviewNote::fromText(storedNote.toString()) : std::nullopt;
                if (!note)
                    return fail(error, "A panel contains an invalid or oversized private review note.");
                reviewNoteUnits += note->size();
                if (reviewNoteUnits > BoardReviewNote::maxBoardUnits)
                    return fail(error, "This storyboard contains too much private review note text.");
                panel.reviewNote = std::move(*note);
            }
            if (!project.reviewExchangeId.isEmpty()) {
                QString const identity = panelObject["reviewExchangeId"].toString();
                if (BoardReviewExchange::validId(identity))
                    panel.reviewExchangeId = identity;
            }
            if (!readCues(panelObject["reviewCues"], panel, cueBudget))
                return fail(error, "A panel contains invalid frame cues, or the storyboard cue limit was exceeded.");
            if (!readCamera(panelObject["camera"], panel))
                return fail(error, "A panel contains an invalid camera key.");
            auto const layers = panelObject["layers"];
            if (!layers.isArray())
                return fail(error, "A panel has an invalid layer list.");
            for (auto const& layerValue : layers.toArray()) {
                BoardLayer layer;
                if (!readLayer(layerValue.toObject(), images, layer))
                    return fail(error, "A panel contains an invalid layer.");
                panel.layers.push_back(std::move(layer));
            }
            shot.panels.push_back(std::move(panel));
        }
        project.shots.push_back(std::move(shot));
    }
    project.captionFields = timing.captionFields;
    return true;
}
