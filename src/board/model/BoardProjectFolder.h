#pragma once

#include "EclipseExport.h"

#include <QByteArray>
#include <QFileInfo>
#include <QSet>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <functional>

struct BoardProject;
namespace BoardSoundtrackReference { class PinnedWave; }

namespace BoardProjectFolder {
inline constexpr qsizetype maxProjectBytes = 128 * 1024 * 1024;
inline constexpr char saveLockName[] = ".eclipse-board-save.lock";
inline constexpr char copyLockName[] = ".eclipse-board-copy.lock";
QRegularExpression const& drawingAssetPattern();
QRegularExpression const& pictureAssetPattern();
struct Published {
    QByteArray manifest;
    QStringList artwork;
};
bool save(QString const& path, QByteArray const& embedded, QString* error, QString const& assetRoot = {},
          std::function<bool()> const& publishBeforeManifest = {}, Published* published = nullptr);
// Write only generated relative files to an already-owned, unpublished folder.
ECLIPSE_BOARD_MODEL_API bool writeEditableCut(BoardProject const& copy,
    std::function<bool(QString const&, QByteArray const&)> const& write, QString* error);
ECLIPSE_BOARD_MODEL_API bool writeEditableCutWithSound(BoardProject const& copy, BoardSoundtrackReference::PinnedWave const& audio,
    std::function<bool(QString const&, QByteArray const&)> const& write, QString* error);
bool assemble(QString const& path, QJsonObject& manifest, QString* error);
bool referencedArtwork(QJsonObject const& manifest, QSet<QString>& used);
bool matchesDigest(QFileInfo const& info, QString const& digest);
bool isLocalDirectory(QFileInfo const& folder);
}
