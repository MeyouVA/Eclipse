// Eclipse - the tools of the Camera view, in one table.
#pragma once

#include "canvas/Canvas.h"

#include <memory>

class ToolHandler;

struct ToolKind {
    enum Trait {
        LeavesDrawing = 1,  // it changes no drawing: a morphing under it stays one
        ForScene = 2,       // it works on the scene or the view, not on a drawing (the wash of the picture goes by that)
    };
    Canvas::Tool tool;
    char const* action;     // its action in menus.xml
    char const* choice;     // ... and what that action says is chosen
    int traits;
    std::unique_ptr<ToolHandler> (*make)(Canvas&);      // null: done by the Camera view itself

    bool is(int which) const { return (traits & which) != 0; }
    static ToolKind const& of(int tool);
    static QVector<ToolKind> const& all();
    // The tool a choice stands for (null: none).
    static ToolKind const* chosen(QString const& choice);
};
