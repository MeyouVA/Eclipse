// Eclipse - the tools that look after themselves.
#pragma once

#include "canvas/tools/ToolHandler.h"

#include <QCoreApplication>

class SplineOffsetTool final : public ToolHandler {
    Q_DECLARE_TR_FUNCTIONS(SplineOffsetTool)

public:
    using ToolHandler::ToolHandler;
    bool press(Pen const& pen) override;
    void move(Pen const& pen) override;
    void release() override;
    void preview(PoseOverride& over) const override;

private:
    QPointF offset() const;
    QPointF m_from, m_now;
};

class StaticCameraTool final : public ToolHandler {
    Q_DECLARE_TR_FUNCTIONS(StaticCameraTool)

public:
    using ToolHandler::ToolHandler;
    bool press(Pen const& pen) override;
    void move(Pen const& pen) override;
    void release() override;
    void cancel() override;
    bool paint(QPainter& painter) const override;

private:
    QPointF m_from, m_now;
    bool m_held = false;
    bool m_inDepth = false;
};
