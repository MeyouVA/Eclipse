#pragma once

#include <QJsonObject>

struct BoardProject;
struct BoardSound;
struct Drawing;

namespace BoardProjectJson {
inline constexpr qsizetype maxEmbeddedImageBytes = 128 * 1024 * 1024;
inline constexpr qsizetype maxEmbeddedImagesBytes = 512 * 1024 * 1024;
enum class ImageEncoding { Native, CleanPng };
QByteArray projectBytes(BoardProject const& project, QString* error, ImageEncoding pictures);
bool encode(BoardProject const& project, QJsonObject& json, QString* error, ImageEncoding pictures);
bool decode(QJsonObject const& json, BoardProject& project, QString* error);
bool supportedDrawing(Drawing const& drawing);
bool validSoundAsset(QString const& asset);
bool validSound(BoardSound const& sound);
}
