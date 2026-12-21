// Eclipse - a read-only snapshot of jobs already in the local Batch Rendering dialog.
#pragma once

#include "animation/ui/io/RenderQueuePlan.h"

#include <QStringList>

namespace render_queue {

struct ReviewRow {
    int queueRow = 0, runNumber = 0, sceneFrames = 0;
    double fps = 0;
    QString scene, folder, suffix, firstFile, lastFile;
    Span span;
    QSize size;
    QStringList notes, issues;
};

struct Review {
    QVector<ReviewRow> rows;
    qsizetype omitted = 0;
};

Review inspectQueue(QVector<RenderQueue::Job> const& jobs);
void showReview(QWidget* parent, QVector<RenderQueue::Job> jobs);

}
