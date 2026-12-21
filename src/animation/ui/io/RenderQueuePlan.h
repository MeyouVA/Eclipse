// Eclipse - effective image-sequence names and spans shared by Batch Rendering and its read-only review.
#pragma once

#include "animation/ui/io/RenderQueue.h"

#include <QFileInfo>
#include <QObject>
#include <QSize>

#include <algorithm>
#include <numeric>

namespace render_queue {

struct Span {
    int first = 0, last = 0;
};

inline Span effectiveSpan(RenderQueue::Job const& job, int frames)
{
    int const first = std::clamp(job.first, 1, std::max(1, frames));
    return {first, job.last <= 0 ? frames : std::clamp(job.last, first, std::max(1, frames))};
}

inline QSize effectiveSize(RenderQueue::Job const& job, QSize size)
{
    return {job.width > 0 ? job.width : size.width(), job.height > 0 ? job.height : size.height()};
}

inline QString stem(RenderQueue::Job const& job) { return QFileInfo(job.scene).completeBaseName(); }

inline QString imageName(QString const& stem, int frame, QString const& suffix)
{
    return QStringLiteral("%1-%2.%3").arg(stem).arg(frame, 4, 10, QLatin1Char('0')).arg(suffix);
}

inline bool alreadyDone(RenderQueue::Job const& job) { return job.status == QObject::tr("Done"); }

inline QVector<int> priorityOrder(QVector<RenderQueue::Job> const& jobs)
{
    QVector<int> order(jobs.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return jobs[a].priority > jobs[b].priority; });
    return order;
}

}
