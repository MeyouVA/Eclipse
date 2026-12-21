// Eclipse - a read-only snapshot of jobs already in the local Batch Rendering dialog.
#pragma once

#include "animation/ui/io/RenderQueueInspect.h"
#include "animation/ui/io/RenderQueuePlan.h"

#include <QHash>
#include <QStringList>

namespace render_queue {

struct ReviewRow {
    int queueRow = 0, runNumber = 0, sceneFrames = 0;
    double fps = 0;
    QString scene, folder, suffix, firstFile, lastFile, sourceRange;
    Span span;
    QSize size;
    QStringList notes, issues;
};

struct Review {
    QVector<ReviewRow> rows;
    qsizetype omitted = 0;
};

Review inspectQueue(QVector<RenderQueue::Job> const& jobs, QHash<QString, SceneHeader> const& sceneHeaders = {});
struct ReviewStagingAction {
    QString unavailable;
    std::function<QString()> addAll;
};

void showReview(QWidget* parent, QVector<RenderQueue::Job> jobs);
void showReviewDialog(QWidget* parent, QVector<RenderQueue::Job> const& jobs, Review const& review,
                      QString const& title = {}, QString const& introduction = {}, ReviewStagingAction const& stage = {});

}
