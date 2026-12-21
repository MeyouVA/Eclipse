// Eclipse - bounded, saved-header-only inspection for Batch Rendering.
#pragma once

#include <QByteArray>
#include <QSize>
#include <QString>
#include <QtTypes>

namespace render_queue {

enum class Location { File, Folder, Missing, ParentIsFile, Unavailable, NotInspected };

struct SceneHeader {
    QSize size;
    int frames = 0;
    double fps = 0;
    QString issue;
    QByteArray digest;
};

Location localLocation(QString const& path);
QString comparablePath(QString const& path);
SceneHeader readSceneHeader(QString const& path, qint64& remaining, bool fingerprint = false);

}
