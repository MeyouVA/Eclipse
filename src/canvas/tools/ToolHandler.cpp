// Eclipse - what a tool that looks after itself may ask of the Camera view.
#include "canvas/tools/ToolHandler.h"

#include "canvas/Canvas.h"

Document& ToolHandler::document() const { return *m_canvas.m_document; }
int ToolHandler::layer() const { return m_canvas.m_layer; }
int ToolHandler::frame() const { return m_canvas.m_frame; }
double ToolHandler::zoom() const { return m_canvas.m_zoom; }
bool ToolHandler::inDrawingView() const { return m_canvas.m_drawingView; }
QTransform ToolHandler::sceneToView() const { return m_canvas.viewTransform(); }
QTransform ToolHandler::cameraToView() const { return m_canvas.cameraViewTransform(); }
void ToolHandler::tell(QString const& text) const { emit m_canvas.message(text); }
