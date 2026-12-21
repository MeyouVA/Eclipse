// Eclipse - serialize the open scene without changing its original, and gather only verified local PCM.
#include "animation/ui/io/PortableSceneCopy.h"

#include "model/scene/Scene.h"
#include "model/scene/SceneProject.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QSet>
#include <QtEndian>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#include "animation/ui/io/PortableSceneLocal.h"
#endif

namespace portable_scene {
namespace {

QString tr(char const* text, int n = -1)
{
    return QCoreApplication::translate("PortableSceneCopy", text, nullptr, n);
}

#ifdef Q_OS_WIN

constexpr qsizetype maxUnits = 300000;
constexpr int maxDrawings = 256;
constexpr qsizetype maxFiles = 640;
constexpr qsizetype maxUses = 128;
constexpr qsizetype maxMedia = 24;
constexpr quint64 maxAudio = 32 * 1024 * 1024;
constexpr quint64 maxArt = 32 * 1024 * 1024;
constexpr qsizetype maxOutput = 96 * 1024 * 1024;

struct Content {
    qsizetype units = maxUnits;
    qsizetype text = 262144;
    quint64 pixels = maxArt;
    int drawings = 0;
    int pictures = 0;
    QStringList audio;

    bool count(qsizetype n)
    {
        units -= n;
        return units >= 0;
    }

    bool literal(QString const& value)
    {
        text -= value.size();
        return text >= 0;
    }

    bool metadata(QVector<QPair<QString, QString>> const& entries)
    {
        if (!count(entries.size()))
            return false;
        for (auto const& [key, val] : entries)
            if (!literal(key) || !literal(val))
                return false;
        return true;
    }

    bool stroke(Stroke const& item)
    {
        return !item.texture && count(item.points.size()) && count(item.thickness.size()) && literal(item.label);
    }

    bool key(Keyframe const& item)
    {
        return count(item.controls.size()) && count(item.controlsZ.size()) && count(item.curves.size())
            && count(item.pose.handles.size()) && count(item.pose.bend.size()) && count(item.pose.quad.size())
            && count(item.pose.warp.size()) && count(item.pose.fx.size()) && count(item.pose.points.size());
    }
};

QString validate(Scene const& scene, Content& measured)
{
    QString const budget = tr("This scene exceeds the size limit for a portable copy.");
    if (scene.width < 1 || scene.height < 1 || scene.width > 8192 || scene.height > 8192
        || qint64(scene.width) * scene.height > 32LL * 1024 * 1024 || !std::isfinite(scene.fps)
        || scene.fps < 1.0 || scene.fps > 240.0 || scene.frameCount() < 1 || scene.frameCount() > 12000
        || scene.layers.isEmpty() || scene.layers.size() > 64 || scene.palette.size() > 4096
        || scene.paletteNames.isEmpty() || scene.paletteNames.size() > 64 || scene.functions.size() > 64)
        return budget;
    if (!scene.references.isEmpty())
        return tr("This scene uses Reference pictures. A portable copy does not open or gather those files.");
    if (std::any_of(scene.paletteLinks.cbegin(), scene.paletteLinks.cend(), [](QString const& link) { return !link.isEmpty(); }))
        return tr("This scene has a linked palette. A portable copy only supports local solid palettes.");
    if (!scene.writes.isEmpty())
        return tr("This scene has Write Outputs. Their paths are not included in a portable copy.");
    if (!scene.controllers.isEmpty() || !scene.symbols.isEmpty() || !scene.graph.nodes.isEmpty() || !scene.graph.cables.isEmpty())
        return tr("This scene uses controllers, symbols, or a custom node graph. A portable copy currently supports an ordinary 2D layer stack.");
    if (scene.colourManaged)
        return tr("Colour-managed scenes are outside this 8-bit portable copy workflow.");
    if (!measured.metadata(scene.metadata) || !measured.count(scene.markers.size()) || !measured.count(scene.sheetMarkers.size())
        || !measured.count(scene.guides.size()) || !measured.count(scene.desk.size()) || !measured.count(scene.backdrops.size()))
        return budget;
    for (auto const& mark : scene.markers)
        if (!measured.literal(mark.name) || !measured.literal(mark.note))
            return budget;
    for (auto const& guide : scene.guides)
        if (!measured.literal(guide.name) || !measured.count(guide.points.size()))
            return budget;
    for (auto const& backdrop : scene.backdrops)
        if (!measured.literal(backdrop.title))
            return budget;
    auto const& board = scene.storyboard;
    if (!measured.literal(board.title) || !measured.literal(board.subtitle) || !measured.literal(board.episode)
        || !measured.literal(board.copyright) || !measured.count(board.shots.size()) || !measured.count(board.captionFields.size()))
        return budget;
    for (QString const& field : board.captionFields)
        if (!measured.literal(field))
            return budget;
    for (auto const& shot : board.shots) {
        if (!shot.clip.isEmpty())
            return tr("The scene's storyboard refers to an imported editorial clip. It is not bundled by Portable Scene Copy.");
        if (!measured.literal(shot.name) || !measured.literal(shot.sequence) || !measured.literal(shot.act)
            || !measured.literal(shot.transition) || !measured.count(shot.panels.size()))
            return budget;
        for (auto const& panel : shot.panels) {
            if (!panel.image.isEmpty())
                return tr("The scene's storyboard uses an external panel picture. It is not bundled by Portable Scene Copy.");
            if (!measured.literal(panel.name) || !measured.count(panel.captions.size()))
                return budget;
            for (auto const& caption : panel.captions)
                if (!measured.literal(caption.field) || !measured.literal(caption.text))
                    return budget;
        }
    }
    for (QString const& name : scene.paletteNames)
        if (!measured.literal(name))
            return budget;
    for (auto const& swatch : scene.palette) {
        if (swatch.kind != Swatch::Solid || swatch.isTexture() || swatch.palette < 0 || swatch.palette >= scene.paletteNames.size())
            return tr("This scene has a non-solid or unsupported palette swatch. Only local solid palettes are supported.");
        if (!measured.literal(swatch.name))
            return budget;
    }
    for (auto const& function : scene.functions) {
        if (function.kind == FunctionColumn::Expression || function.kind == FunctionColumn::Path3D || !function.expression.isEmpty())
            return tr("Expression and 3D function columns are outside this portable copy workflow.");
        if (!measured.literal(function.name) || !measured.count(function.path.size()))
            return budget;
        for (auto const* curve : {&function.curve, &function.velocity}) {
            if (!measured.count(curve->keys.size()))
                return budget;
            for (auto const& key : curve->keys)
                if (!measured.key(key))
                    return budget;
        }
    }
    for (qsizetype i = 0; i < scene.layers.size(); ++i) {
        Layer const& layer = scene.layers[i];
        auto problem = [&](QString const& reason) {
            return tr("Layer %1 (%2): %3").arg(i + 1).arg(layer.name.left(120), reason);
        };
        if (!measured.literal(layer.name) || !measured.metadata(layer.metadata) || !measured.count(layer.cells.size())
            || !measured.count(layer.keys.size()) || !measured.count(layer.frameMarks.size()) || !measured.count(layer.keyExposures.size())
            || !measured.count(layer.links.size()) || !measured.count(layer.paletteOverrides.size()))
            return budget;
        if (layer.kind < Layer::DrawingLayer || layer.kind > Layer::Group || layer.symbolId || !layer.bones.isEmpty() || layer.hasWarp()
            || !layer.quad.isEmpty() || layer.pointDeformer.any() || layer.constraint.kind != Constraint::None || !layer.morphs.isEmpty()
            || !layer.drivers.isEmpty() || !layer.customAttributes.isEmpty() || !layer.published.isEmpty() || layer.glue
            || !layer.notes.isEmpty() || !layer.ink.isEmpty() || !layer.pictures.isEmpty() || !layer.trackers.isEmpty()
            || !layer.skin.isEmpty() || !layer.influences.isEmpty())
            return problem(tr("a special rig, drawing mode, or annotation is not supported."));
        if (!layer.effects.isEmpty() || !layer.colourSpace.isEmpty())
            return problem(tr("effects (even disabled ones) and per-layer colour conversions are not copied."));
        for (auto const& key : layer.keys)
            if (!measured.key(key))
                return budget;
        if (layer.kind != Layer::Sound && (!layer.soundFile.isEmpty() || !layer.soundClips.isEmpty()))
            return problem(tr("this layer has an unexpected sound reference."));
        if (!layer.soundFile.isEmpty())
            measured.audio.append(layer.soundFile);
        if (layer.soundClips.size() > maxUses || !measured.count(layer.soundFrames.size()) || !measured.count(layer.soundEffects.size())
            || !measured.literal(layer.lipsync))
            return budget;
        for (auto const& clip : layer.soundClips) {
            if (clip.file.isEmpty())
                return problem(tr("a sound clip has no source file."));
            if (!measured.count(clip.envelope.size()))
                return budget;
            measured.audio.append(clip.file);
        }
        if (measured.audio.size() > maxUses)
            return budget;
        if (layer.drawings.size() > maxDrawings - measured.drawings)
            return budget;
        measured.drawings += int(layer.drawings.size());
        for (Drawing const& drawing : layer.drawings) {
            if (!drawing.model.isEmpty() || !drawing.rig.isEmpty() || !drawing.scanInfo.isEmpty())
                return problem(tr("a drawing uses a model, special rig, or scan provenance that is not supported."));
            if (!measured.literal(drawing.name) || !measured.literal(drawing.set)
                || drawing.pictures.size() > maxDrawings - measured.pictures)
                return budget;
            measured.pictures += int(drawing.pictures.size());
            for (auto const& picture : drawing.pictures) {
                if (picture.linked)
                    return problem(tr("a picture is linked to an external file. Only already embedded pictures can be copied."));
                QImage const& image = picture.image;
                auto const format = image.format();
                if (image.isNull() || image.width() > 8192 || image.height() > 8192 || image.devicePixelRatio() != 1.0
                    || (format != QImage::Format_ARGB32 && format != QImage::Format_ARGB32_Premultiplied
                        && format != QImage::Format_RGB32 && format != QImage::Format_RGB888
                        && format != QImage::Format_RGBA8888 && format != QImage::Format_RGBA8888_Premultiplied
                        && format != QImage::Format_RGBX8888)
                    || picture.ownProfile || !picture.colourSpace.isEmpty()
                    || (image.colorSpace().isValid() && image.colorSpace() != QColorSpace(QColorSpace::SRgb)))
                    return problem(tr("a picture is missing or is not an ordinary embedded 8-bit RGB image."));
                if (quint64(image.sizeInBytes()) > measured.pixels || !measured.literal(picture.file))
                    return budget;
                measured.pixels -= quint64(image.sizeInBytes());
                if (!measured.literal(picture.label) || !measured.count(picture.clip.size()))
                    return budget;
                for (auto const& ring : picture.clip)
                    if (!measured.count(ring.size()))
                        return budget;
            }
            for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
                auto const& strokes = drawing.strokesOf(sheet);
                auto const& fills = drawing.fillsOf(sheet);
                if (!measured.count(strokes.size()) || !measured.count(fills.size()))
                    return budget;
                for (Stroke const& stroke : strokes) {
                    if (stroke.texture)
                        return problem(tr("textured strokes are not supported."));
                    if (!measured.stroke(stroke))
                        return budget;
                }
                for (Fill const& fill : fills) {
                    if (!fill.text.isEmpty() || fill.texture)
                        return problem(tr("editable text and textured fills are not supported in a portable copy."));
                    if (!measured.literal(fill.label) || !measured.count(fill.outlines.size()) || !measured.count(fill.contours.size()))
                        return budget;
                    for (auto const& ring : fill.outlines)
                        if (!measured.count(ring.size()))
                            return budget;
                    for (auto const& stroke : fill.contours) {
                        if (stroke.texture)
                            return problem(tr("a textured fill contour is not supported."));
                        if (!measured.stroke(stroke))
                            return budget;
                    }
                }
            }
        }
    }
    return {};
}

struct Wave {
    int rate = 0;
    int channels = 0;
};

std::optional<Wave> wave(QByteArray const& head, quint64 size)
{
    // This route does not call a decoder. Only ordinary RIFF PCM with a single fmt and data chunk
    // is gathered. The 44-byte header also proves the native reader recognizes exactly this payload.
    if (head.size() != 44 || !head.startsWith("RIFF") || head.mid(8, 8) != "WAVEfmt " || head.mid(36, 4) != "data")
        return std::nullopt;
    auto const u16 = [&](int at) { return qFromLittleEndian<quint16>(head.constData() + at); };
    auto const u32 = [&](int at) { return qFromLittleEndian<quint32>(head.constData() + at); };
    int const channels = u16(22);
    quint32 const rate = u32(24), pcm = u32(40);
    unsigned int const stride = unsigned(channels) * 2;
    if (quint64(u32(4)) + 8 != size || quint64(pcm) + 44 != size || u32(16) != 16 || u16(20) != 1 || u16(34) != 16
        || (channels != 1 && channels != 2) || rate < 8000 || rate > 192000 || u16(32) != stride
        || u32(28) != rate * stride || !pcm || pcm % stride)
        return std::nullopt;
    return Wave{int(rate), channels};
}

struct Media {
    local::Stamp stamp;
    QByteArray digest;
    QString relative;
};

struct Source {
    QStringList relative;
    qsizetype media = -1;
};

QString soundName(QString const& leaf, QSet<QString>& used)
{
    QString const stem = leaf.first(leaf.size() - 4).left(78);
    int serial = 1;
    QString candidate = stem + QStringLiteral(".wav");
    while (!local::ordinaryName(candidate) || used.contains(candidate.toCaseFolded()))
        candidate = stem + u'-' + QString::number(++serial) + QStringLiteral(".wav");
    used.insert(candidate.toCaseFolded());
    return QStringLiteral("audio/") + candidate;
}

QString mediaProblem(QStringList const& relative, QString const& message)
{
    return tr("%1: %2").arg(QDir::toNativeSeparators(relative.join(u'/')), message);
}

QJsonObject snapshot(Scene scene)
{
    // A portable document opens in the recipient's workspace. Never import the originating window geometry.
    scene.uiState = {};
    QHash<qint64, QImage> owned;
    for (Layer& layer : scene.layers) {
        for (Drawing& drawing : layer.drawings) {
            for (Picture& picture : drawing.pictures) {
                // The stock writer may reuse cached imported image bytes. Encode ordinary PNG from
                // the owned pixels instead. An embedded picture uses its file name only as a label.
                auto it = owned.constFind(picture.image.cacheKey());
                if (it == owned.cend())
                    it = owned.insert(picture.image.cacheKey(), picture.image.copy());
                picture.image = *it;
                picture.file = QDir::fromNativeSeparators(picture.file).section(u'/', -1);
            }
        }
    }
    return scene.toJson();
}

bool rewriteAudio(QJsonObject& json, QHash<QString, QString> const& mapped)
{
    auto redirect = [&](QJsonObject& object, QLatin1StringView file, QLatin1StringView relative) {
        QString const raw = object[file].toString();
        if (raw.isEmpty())
            return object[relative].toString().isEmpty();
        auto const found = mapped.constFind(raw);
        if (found == mapped.cend())
            return false;
        // Scene::load already resolves the relative field if the absolute field is absent.
        // There must not be a source (nor a staging directory) fallback.
        object.remove(file);
        object[relative] = *found;
        return true;
    };
    auto layers = json["layers"].toArray();
    for (qsizetype i = 0; i < layers.size(); ++i) {
        auto layer = layers[i].toObject();
        if (!redirect(layer, QLatin1String("soundFile"), QLatin1String("soundRelative")))
            return false;
        auto clips = layer["soundClips"].toArray();
        for (qsizetype c = 0; c < clips.size(); ++c) {
            auto clip = clips[c].toObject();
            if (!redirect(clip, QLatin1String("file"), QLatin1String("relative")))
                return false;
            clips[c] = clip;
        }
        if (!clips.isEmpty())
            layer["soundClips"] = clips;
        layers[i] = layer;
    }
    json["layers"] = layers;
    return true;
}
#endif

} // namespace

struct Plan::Data {
    QString issue;
    QVector<Row> rows;
    QString published;
#ifdef Q_OS_WIN
    local::Path root;
    QString manifest;
    local::Identity sourceId;
    local::Stamp manifestStamp;
    QVector<Media> media;
    QHash<QString, Source> sources;
    QJsonObject json;
    std::optional<local::Path> destination;
    local::Identity destinationId;

    QString inspect(Scene const& scene, QString const& original)
    {
        auto path = local::absolute(original);
        if (!path || path->parts.size() < 2 || !path->parts.last().endsWith(u".ecl", Qt::CaseInsensitive))
            return tr("Open a scene saved in an ordinary local project folder first.");
        manifest = path->parts.takeLast();
        root = *path;
        Content measured;
        if (QString const why = validate(scene, measured); !why.isEmpty())
            return why;
        auto const directory = local::directory(root);
        if (!directory)
            return tr("The source must be on an ordinary local NTFS drive without shared, redirected, or linked folders.");
        sourceId = directory->identity();
        std::vector<local::Handle> parents;
        auto const file = local::fileIn(*directory, {manifest}, false, parents);
        auto const project = local::inspect(file, false);
        if (!project || project->id.volume != sourceId.volume)
            return tr("The active scene file is missing, busy, or is not a single-linked ordinary project file.");
        manifestStamp = *project;
        rows.append({tr("Open scene"), tr("%1 layers, %2 frames, %3 × %4 at %5 fps")
            .arg(scene.layers.size()).arg(scene.frameCount()).arg(scene.width).arg(scene.height).arg(QLocale().toString(scene.fps))});
        rows.append({tr("Editable art"), tr("%1 drawings, %2 embedded pictures").arg(measured.drawings).arg(measured.pictures)});
        rows.append({tr("Local palettes"), tr("%1 palettes, %2 solid swatches").arg(scene.paletteNames.size()).arg(scene.palette.size())});

        struct Pending {
            QStringList relative;
            local::Handle held;
        };
        std::vector<Pending> pending;
        quint64 bytes = 0;
        QSet<QString> taken;
        QString const prefix = root.text() + u'/';
        for (QString const& raw : measured.audio) {
            if (sources.contains(raw))
                continue;
            auto const declared = local::absolute(raw);
            if (!declared || !declared->text().startsWith(prefix) || declared->parts.size() <= root.parts.size())
                return tr("A sound reference is not an ordinary absolute path within this scene's folder. Outside, relative, and redirected sources are not gathered.");
            QStringList const relative = declared->parts.mid(root.parts.size());
            if (!relative.last().endsWith(u".wav", Qt::CaseInsensitive))
                return mediaProblem(relative, tr("Only local 16-bit PCM WAV sources are supported."));
            auto audio = local::fileIn(*directory, relative, true, parents);
            auto const stamp = local::inspect(audio, false);
            if (!stamp || stamp->id.volume != sourceId.volume || stamp->id == manifestStamp.id || stamp->size < 46)
                return mediaProblem(relative, tr("Not a readable single-linked local file. Missing, busy, and redirected sources are not copied."));
            auto const existing = std::find_if(media.cbegin(), media.cend(), [&](Media const& m) { return m.stamp.id == stamp->id; });
            bool const fresh = existing == media.cend();
            qsizetype const index = fresh ? media.size() : existing - media.cbegin();
            if (fresh) {
                if (media.size() >= maxMedia || stamp->size > maxAudio - bytes)
                    return tr("This scene exceeds the portable copy limit of 24 local WAV files or 32 MiB of audio.");
                bytes += stamp->size;
                pending.push_back({relative, std::move(audio)});
                media.append({*stamp, {}, soundName(relative.last(), taken)});
            }
            sources.insert(raw, {relative, index});
        }
        // All dependency paths and combined sizes are validated before any media bytes are read.
        for (qsizetype i = 0; i < media.size(); ++i) {
            Media& asset = media[i];
            auto const& originalFile = pending[size_t(i)];
            auto const spec = wave(local::read(originalFile.held, 44), asset.stamp.size);
            if (!spec)
                return mediaProblem(originalFile.relative, tr("Not a plain, complete mono or stereo 16-bit PCM WAV file."));
            QByteArray const data = local::read(originalFile.held, asset.stamp.size, true);
            if (quint64(data.size()) != asset.stamp.size || local::inspect(originalFile.held, false) != asset.stamp)
                return mediaProblem(originalFile.relative, tr("The sound changed or could not be read."));
            asset.digest = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
            rows.append({QDir::toNativeSeparators(originalFile.relative.join(u'/')),
                         tr("%1  |  %2 Hz, %3, %4 bytes")
                             .arg(QDir::toNativeSeparators(asset.relative), QLocale().toString(spec->rate),
                                  spec->channels == 1 ? tr("mono") : tr("stereo"), QLocale().toString(asset.stamp.size))});
        }
        if (media.isEmpty())
            rows.append({tr("Audio"), tr("No sound files are used in this scene.")});
        json = snapshot(scene);
        for (QJsonValue const& image : json["images"].toObject())
            if (!QByteArray::fromBase64(image.toString().toLatin1()).startsWith(QByteArray("\x89PNG\r\n\x1a\n", 8)))
                return tr("An embedded picture could not be encoded as ordinary PNG.");
        QHash<QString, QString> mapped;
        for (auto it = sources.cbegin(); it != sources.cend(); ++it)
            mapped.insert(it.key(), media[it->media].relative);
        if (!rewriteAudio(json, mapped))
            return tr("The scene contains a sound reference that was not in the reviewed plan.");
        return {};
    }

    QString select(QString const& folder)
    {
        destination.reset();
        auto picked = local::absolute(folder);
        if (!picked || picked->parts.isEmpty())
            return tr("Choose an existing output folder on an ordinary local NTFS drive.");
        auto const parent = local::directory(*picked, FILE_TRAVERSE | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY);
        if (!parent)
            return tr("The chosen folder is unavailable, linked, redirected, or not writable.");
        if (std::find(parent->ids.cbegin(), parent->ids.cend(), sourceId) != parent->ids.cend())
            return tr("Choose a location outside the original scene's folder.");
        destinationId = parent->identity();
        destination = std::move(picked);
        return {};
    }

    QString publish(QString const& name)
    {
        if (!destination || !local::ordinaryName(name) || name.size() > 70)
            return tr("Choose a destination and enter a valid new folder name (up to 70 characters).");
        auto const parent = local::directory(*destination, FILE_TRAVERSE | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY);
        if (!parent || parent->identity() != destinationId
            || std::find(parent->ids.cbegin(), parent->ids.cend(), sourceId) != parent->ids.cend())
            return tr("The chosen destination changed. Choose it again. No copy was published.");
        if (!local::absent(parent->leaf(), name))
            return tr("The output folder already exists or cannot be checked. Choose a new name; nothing will be overwritten.");

        QJsonObject manifestJson = json;
        auto contents = SceneProject::split(manifestJson, name, {}, false);
        auto const sceneName = name + QStringLiteral(".ecl");
        contents.files.insert(sceneName, QJsonDocument(manifestJson).toJson(QJsonDocument::Compact));
        contents.files.insert(name + QStringLiteral(".elements"), QJsonDocument(contents.table).toJson(QJsonDocument::Indented));
        auto const output = destination->text() + u'/' + name + u'/';
        QSet<QString> names;
        qsizetype written = 0;
        for (auto it = contents.files.cbegin(); it != contents.files.cend(); ++it) {
            auto const parts = it.key().split(u'/');
            if (output.size() + it.key().size() > local::maxPath || it.value().isEmpty()
                || !std::all_of(parts.cbegin(), parts.cend(), local::ordinaryName) || names.contains(it.key().toCaseFolded()))
                return tr("A generated drawing, palette, or scene filename is not safe at this location. Use a shorter output path or a different name.");
            names.insert(it.key().toCaseFolded());
            if (it.value().size() > maxOutput - written)
                return tr("The generated scene exceeds the size limit for a portable copy.");
            written += it.value().size();
        }
        for (auto const& asset : media)
            if (output.size() + asset.relative.size() > local::maxPath)
                return tr("The destination path is too long for the gathered audio files.");
        if (contents.files.size() > maxFiles)
            return tr("The generated scene has too many files for a portable copy.");

        auto const directory = local::directory(root);
        std::vector<local::Handle> ancestors, audioHandles;
        if (!directory || directory->identity() != sourceId)
            return tr("The source folder changed. Open Prepare Portable Scene Copy again.");
        auto const file = local::fileIn(*directory, {manifest}, false, ancestors);
        if (local::inspect(file, false) != manifestStamp)
            return tr("The active scene file changed. Open Prepare Portable Scene Copy again.");
        std::vector<QByteArray> audio;
        audio.resize(size_t(media.size()));
        for (auto it = sources.cbegin(); it != sources.cend(); ++it) {
            auto const& asset = media.at(it->media);
            auto input = local::fileIn(*directory, it->relative, true, ancestors);
            if (local::inspect(input, false) != asset.stamp)
                return mediaProblem(it->relative, tr("The source file changed. Open Prepare Portable Scene Copy again."));
            auto& bytes = audio[size_t(it->media)];
            if (bytes.isEmpty()) {
                bytes = local::read(input, asset.stamp.size);
                if (quint64(bytes.size()) != asset.stamp.size || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) != asset.digest)
                    return mediaProblem(it->relative, tr("The PCM bytes changed. Open Prepare Portable Scene Copy again."));
            }
            audioHandles.push_back(std::move(input));
        }

        local::Staging stage(parent->leaf());
        auto failed = [&](QString const& reason) {
            return stage.discard() ? reason
                : reason + u'\n' + tr("A temporary folder named %1 could not be fully removed. No output folder was published.").arg(stage.name());
        };
        if (!stage.isValid())
            return failed(tr("Could not create a temporary folder in the chosen location."));
        for (auto it = contents.files.cbegin(); it != contents.files.cend(); ++it)
            if (!stage.addFolderFile(it.key(), it.value()))
                return failed(tr("Could not finish the copy in the chosen location. No output folder was published."));
        for (qsizetype i = 0; i < media.size(); ++i)
            if (!stage.addFolderFile(media[i].relative, audio[size_t(i)]))
                return failed(tr("Could not finish copying the audio. No output folder was published."));
        if (!stage.publish(parent->leaf(), name))
            return failed(tr("Could not publish the new folder. Nothing was overwritten."));
        published = output + sceneName;
        return {};
    }
#endif
};

Plan::Plan(Scene const& scene, QString const& original)
    : m_data(std::make_unique<Data>())
{
#ifdef Q_OS_WIN
    m_data->issue = m_data->inspect(scene, original);
#else
    Q_UNUSED(scene);
    Q_UNUSED(original);
    m_data->issue = tr("Portable Scene Copy currently requires an ordinary local Windows NTFS folder.");
#endif
}

Plan::~Plan() = default;
QString Plan::problem() const { return m_data->issue; }
QVector<Plan::Row> const& Plan::rows() const { return m_data->rows; }

QString Plan::selectParent(QString const& folder)
{
#ifdef Q_OS_WIN
    if (m_data->issue.isEmpty())
        return m_data->select(folder);
#else
    Q_UNUSED(folder);
#endif
    return m_data->issue;
}

QString Plan::publish(QString const& name)
{
#ifdef Q_OS_WIN
    if (m_data->issue.isEmpty())
        return m_data->publish(name);
#else
    Q_UNUSED(name);
#endif
    return m_data->issue;
}

QString Plan::output() const { return m_data->published; }

} // namespace portable_scene
