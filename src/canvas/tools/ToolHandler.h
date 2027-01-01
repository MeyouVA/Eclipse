// Eclipse - a tool of the Camera view that looks after itself: what a press, a drag and a release do, and what it shows.
// (A new tool: an entry of Canvas::Tool, a row in ToolKinds.cpp, a handler in this folder, and its action in menus.xml.)
#pragma once

#include <QPointF>
#include <QTransform>

class Canvas;
class Document;
class QPainter;
struct PoseOverride;

class ToolHandler {
public:
    struct Pen {
        QPointF at;         // in the widget
        float pressure = 1.0f;
        Qt::KeyboardModifiers modifiers;
    };
    explicit ToolHandler(Canvas& canvas) : m_canvas(canvas) {}
    virtual ~ToolHandler() = default;
    ToolHandler(ToolHandler const&) = delete;
    ToolHandler& operator=(ToolHandler const&) = delete;

    // The pen went down: true when the tool takes hold of something, and is to be told of the moves and the release.
    virtual bool press(Pen const& pen) = 0;
    virtual void move(Pen const& pen) { Q_UNUSED(pen); }
    virtual void release() {}
    // What was begun is given up: nothing is kept of it.
    virtual void cancel() {}
    // A layer shown elsewhere while it is dragged.
    virtual void preview(PoseOverride& over) const { Q_UNUSED(over); }
    // What the tool shows over the picture (in the widget's pixels); false: nothing of its own.
    virtual bool paint(QPainter& painter) const { Q_UNUSED(painter); return false; }

protected:
    Document& document() const;
    int layer() const;
    int frame() const;
    double zoom() const;
    bool inDrawingView() const;
    // From the scene to the widget, and from the picture the camera sees to the widget.
    QTransform sceneToView() const;
    QTransform cameraToView() const;
    // A line in the status bar.
    void tell(QString const& text) const;

private:
    Canvas& m_canvas;
};
