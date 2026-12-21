#include "model/scene/WiredGroupRig.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryFile>

namespace {
QString tr(char const* message)
{
    return QCoreApplication::translate("WiredGroupRig", message);
}

bool fail(QString* error, QString const& message)
{
    if (error)
        *error = message;
    return false;
}

bool rigFilename(QFileInfo const& path)
{
    return path.suffix().compare(QLatin1String("eclrig"), Qt::CaseInsensitive) == 0
        && !path.fileName().contains(u':');
}

bool emptyArray(QJsonObject const& object, QLatin1StringView key)
{
    auto const value = object.value(key);
    return value.isUndefined() || (value.isArray() && value.toArray().isEmpty());
}
}

bool WiredGroupRig::save(QString const& path, QString* error) const
{
    QFileInfo const target(path);
    if (!rigFilename(target))
        return fail(error, tr("Use a new filename ending in .eclrig."));
    if (target.exists() || target.isSymLink() || target.isJunction())
        return fail(error, tr("A file or folder already occupies this name. Choose a new name."));
    QJsonObject const payload{{"format", QStringLiteral("eclipse-wired-group")}, {"version", 1},
                              {"group", m_group}, {"scene", m_piece.toJson()}};
    QByteArray const bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    if (bytes.size() > maxBytes)
        return fail(error, tr("This wired group is too large to save."));
    if (!decode(payload, error))
        return false;
    QTemporaryFile staging(target.absoluteDir().filePath(QStringLiteral(".eclipse-rig-XXXXXX")));
    if (!staging.open() || staging.write(bytes) != bytes.size() || !staging.flush())
        return fail(error, staging.errorString());
    staging.close();
    if (staging.error() != QFileDevice::NoError || !staging.rename(target.absoluteFilePath()))
        return fail(error, tr("Could not publish the wired group. Check the folder and choose an unused filename."));
    staging.setAutoRemove(false);
    return true;
}

std::optional<WiredGroupRig> WiredGroupRig::load(QString const& path, QString* error)
{
    auto refuse = [error](QString const& message) -> std::optional<WiredGroupRig> {
        fail(error, message);
        return std::nullopt;
    };
    QFileInfo const info(path);
    if (!rigFilename(info) || !info.isFile() || info.isSymLink())
        return refuse(tr("Choose a regular wired group file ending in .eclrig."));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return refuse(file.errorString());
    auto const bytes = file.read(maxBytes + 1);
    if (bytes.size() > maxBytes || file.error() != QFileDevice::NoError || !file.atEnd())
        return refuse(tr("This wired group is too large or could not be read."));
    return decode(QJsonDocument::fromJson(bytes).object(), error);
}

std::optional<WiredGroupRig> WiredGroupRig::decode(QJsonObject const& data, QString* error)
{
    auto refuse = [error](QString const& message) -> std::optional<WiredGroupRig> {
        fail(error, message);
        return std::nullopt;
    };
    if (data.size() != 4 || data["format"].toString() != QLatin1String("eclipse-wired-group")
        || data["version"].toInt() != 1 || !data["scene"].isObject())
        return refuse(tr("This is not a supported Eclipse wired group file."));
    int const group = data["group"].toInt();
    QJsonObject const json = data["scene"].toObject();
    int const frames = json["frames"].toInt();
    QJsonArray const layers = json["layers"].toArray();
    QJsonObject const graph = json["graph"].toObject();
    if (group < 1 || group > maxFileId || frames < 1 || frames > maxFrames
        || layers.isEmpty() || layers.size() > maxLayers
        || json["width"].toInt() < 1 || json["width"].toInt() > 32768
        || json["height"].toInt() < 1 || json["height"].toInt() > 32768
        || graph["nodes"].toArray().size() > maxNodes || graph["cables"].toArray().size() > maxCables
        || graph["backdrops"].toArray().size() > maxNodes)
        return refuse(tr("The wired group is empty or outside its supported size limits."));

    // Exclude external file lookups and global asset registration before calling the ordinary scene parser.
    if (json.contains("images") || json.contains("textures") || json.contains("folderLayout"))
        return refuse(tr("A wired group cannot refer to media or installed assets."));
    for (auto const* key : {"references", "symbols", "controllers", "functions", "palette", "paletteLinks", "writes"})
        if (!emptyArray(json, QLatin1String(key)))
            return refuse(tr("A wired group cannot contain external dependencies, symbols, controllers or shared palettes."));
    for (QJsonValue const& owner : json["paletteOwners"].toArray())
        if (!owner.isDouble() || owner.toDouble() != 0)
            return refuse(tr("A wired group cannot contain shared palettes."));
    for (QJsonValue const& value : layers) {
        auto const layer = value.toObject();
        auto const kind = layer["kind"].toString();
        if ((!kind.isEmpty() && kind != QLatin1String("drawing") && kind != QLatin1String("peg"))
            || layer["id"].toInt() < 1 || layer["id"].toInt() > maxFileId
            || !layer["soundFile"].toString().isEmpty() || !layer["soundRelative"].toString().isEmpty()
            || !emptyArray(layer, QLatin1String("soundClips")) || !emptyArray(layer, QLatin1String("effects"))
            || !emptyArray(layer, QLatin1String("pictures")) || layer["cells"].toArray().size() != frames)
            return refuse(tr("A wired group contains an unsupported or invalid layer."));
        for (QJsonValue const& drawing : layer["drawings"].toArray())
            if (!drawing.isObject() || drawing.toObject().contains("model") || drawing.toObject().contains("pictures"))
                return refuse(tr("A wired group cannot contain a linked or embedded media drawing."));
    }

    Scene parsed;
    if (!Scene::fromJson(json, parsed, error))
        return std::nullopt;
    auto rig = capture(parsed, group, error);
    if (!rig)
        return std::nullopt;
    if (rig->omittedOutputs() || rig->m_piece.toJson() != json)
        return refuse(tr("This wired group has parts that could not be read exactly. No part of it was inserted."));
    return rig;
}
