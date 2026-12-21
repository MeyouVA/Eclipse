#pragma once

#include <QByteArray>
#include <QString>

class QDir;
struct BoardProject;

namespace BoardExport::AnimationBatch {

struct LocalSound {
    QString source;
    QString projectFile;
    QByteArray signature;
    qint64 framesAtPlaybackRate = 0;
    qint64 bytes = 0;

    bool unchanged() const;
};

bool copyPortableSound(BoardProject const& project, QString const& projectFile, QDir const& staging,
                       int copies, LocalSound& sound, QString* error);

}
