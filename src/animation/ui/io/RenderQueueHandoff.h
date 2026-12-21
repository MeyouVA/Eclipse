// Eclipse - preview a portable Storyboard handoff without queuing or rendering jobs.
#pragma once

#include "animation/ui/io/RenderQueue.h"

namespace render_queue {
void showHandoffPlan(QWidget& parent, QVector<RenderQueue::Job> queued);
}
