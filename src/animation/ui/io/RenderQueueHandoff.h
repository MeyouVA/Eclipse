// Eclipse - temporary handoff plans, never part of the runnable Batch Rendering queue.
#pragma once

#include <QString>
#include <QVector>

class RenderQueue;

namespace render_queue {

struct StagedShot {
    int ordinal = 0;
    qint64 boardFirst = 0, boardLast = 0;
    int localFirst = 0, localLast = 0;
    QString scene, folder, firstImage, lastImage;
};

struct StagedHandoff {
    QString sourceRoot, outputRoot;
    QVector<StagedShot> shots;
};

using HandoffStaging = QVector<StagedHandoff>;

qsizetype stagedShotCount(HandoffStaging const& staging);
void showHandoffPlan(RenderQueue& queue, HandoffStaging& staging);
void showHandoffStaging(RenderQueue& queue, HandoffStaging& staging);

}
