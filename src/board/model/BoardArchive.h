#pragma once

#include "EclipseExport.h"
#include "board/model/BoardProjectFolder.h"

#include <QByteArray>
#include <QString>

struct BoardProject;

namespace BoardArchive {
// Evidence from the exact bytes the standard unpack wrote. Not stored in the archive or cache marker.
struct CacheEvidence {
    BoardProjectFolder::Published project;
    QByteArray audio;
    QString audioAsset;
};
ECLIPSE_BOARD_MODEL_API bool pack(BoardProject const& project, QString const& projectFile, QString const& archive, QString* error = nullptr);
ECLIPSE_BOARD_MODEL_API QString extract(QString const& archive, QString const& directory, QString* error = nullptr);
QString extract(QString const& archive, QString const& directory, QString* error, CacheEvidence* evidence);
ECLIPSE_BOARD_MODEL_API QString restore(QString const& archive, QString const& directory, QString* error = nullptr);
}
