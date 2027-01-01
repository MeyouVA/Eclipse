// Eclipse - the table of the tools, in the order of Canvas::Tool.
#include "canvas/tools/ToolKinds.h"

#include "canvas/tools/Tools.h"

#include <algorithm>

namespace {

using K = ToolKind;

template <typename Handler>
std::unique_ptr<ToolHandler> made(Canvas& canvas)
{
    return std::make_unique<Handler>(canvas);
}

}

QVector<ToolKind> const& ToolKind::all()
{
    static QVector<ToolKind> const kinds = {
        {Canvas::Select, "ToolSelect", "select", 0, nullptr},
        {Canvas::Transform, "ToolTransform", "transform", K::LeavesDrawing | K::ForScene, nullptr},
        {Canvas::Brush, "ToolBrush", "brush", 0, nullptr},
        {Canvas::Eraser, "ToolEraser", "eraser", 0, nullptr},
        {Canvas::Paint, "ToolPaint", "paint", 0, nullptr},
        {Canvas::Hand, "ToolHand", "hand", K::LeavesDrawing | K::ForScene, nullptr},
        {Canvas::Pencil, "ToolPencil", "pencil", 0, nullptr},
        {Canvas::Line, "ToolLine", "line", 0, nullptr},
        {Canvas::Rectangle, "ToolRectangle", "rectangle", 0, nullptr},
        {Canvas::Ellipse, "ToolEllipse", "ellipse", 0, nullptr},
        {Canvas::ContourEditor, "ToolContourEditor", "contour", 0, nullptr},
        {Canvas::Rigging, "ToolRigging", "rigging", K::LeavesDrawing | K::ForScene, nullptr},
        {Canvas::IK, "ToolIK", "ik", K::LeavesDrawing | K::ForScene, nullptr},
        {Canvas::Dropper, "ToolDropper", "dropper", K::LeavesDrawing, nullptr},
        {Canvas::Zoom, "ToolZoom", "zoom", K::LeavesDrawing | K::ForScene, nullptr},
        {Canvas::Polyline, "ToolPolyline", "polyline", 0, nullptr},
        {Canvas::PaintUnpainted, "ToolPaintUnpainted", "paintunpainted", 0, nullptr},
        {Canvas::Repaint, "ToolRepaint", "repaint", 0, nullptr},
        {Canvas::Unpaint, "ToolUnpaint", "unpaint", 0, nullptr},
        {Canvas::Text, "ToolText", "text", 0, nullptr},
        {Canvas::RotateView, "ToolRotateView", "rotateview", K::LeavesDrawing | K::ForScene, nullptr},
        {Canvas::Cutter, "ToolCutter", "cutter", 0, nullptr},
        {Canvas::StrokeTool, "ToolStroke", "stroke", 0, nullptr},
        {Canvas::CloseGap, "ToolCloseGap", "closegap", 0, nullptr},
        {Canvas::EditGradient, "ToolEditGradient", "gradient", 0, nullptr},
        {Canvas::Reposition, "ToolReposition", "reposition", K::LeavesDrawing, nullptr},
        {Canvas::Stamp, "ToolStamp", "stamp", 0, nullptr},
        {Canvas::PencilEditor, "ToolPencilEditor", "pencileditor", 0, nullptr},
        {Canvas::Perspective, "ToolPerspective", "perspective", 0, nullptr},
        {Canvas::Ink, "ToolInk", "ink", 0, nullptr},
        {Canvas::SmoothEditor, "ToolSmoothEditor", "smootheditor", 0, nullptr},
        {Canvas::Envelope, "ToolEnvelope", "envelope", 0, nullptr},
        {Canvas::Morphing, "ToolMorphing", "morphing", K::LeavesDrawing, nullptr},
        {Canvas::RepaintBrush, "ToolRepaintBrush", "repaintbrush", 0, nullptr},
        {Canvas::SplineOffset, "ToolSplineOffset", "splineoffset", K::LeavesDrawing | K::ForScene, made<SplineOffsetTool>},
        {Canvas::Turn3D, "ToolTurn3D", "turn3d", K::LeavesDrawing | K::ForScene, nullptr},
        {Canvas::PencilRetouch, "ToolPencilRetouch", "pencilretouch", 0, nullptr},
        {Canvas::ShiftTrace, "ToolShiftTrace", "shifttrace", 0, nullptr},
        {Canvas::DrawingPivot, "ToolDrawingPivot", "drawingpivot", 0, nullptr},
        {Canvas::StaticCamera, "ToolStaticCamera", "staticcamera", K::LeavesDrawing | K::ForScene, made<StaticCameraTool>},
    };
    return kinds;
}

ToolKind const& ToolKind::of(int tool)
{
    return all()[std::clamp(tool, 0, int(all().size()) - 1)];
}

ToolKind const* ToolKind::chosen(QString const& choice)
{
    for (ToolKind const& kind : all())
        if (choice == QLatin1String(kind.choice))
            return &kind;
    return nullptr;
}
