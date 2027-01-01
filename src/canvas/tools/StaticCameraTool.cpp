// Eclipse - Static Camera Transform: the camera's framing moved for the whole scene, or (Alt) in depth.
#include "canvas/tools/Tools.h"

#include "model/document/Commands.h"

#include <QLineF>
#include <QPainter>

#include <algorithm>

bool StaticCameraTool::press(Pen const& pen)
{
    if (inDrawingView() || document().scene().cameraIndex() < 0) {
        tell(tr("Static Camera Transform moves the camera the Camera view looks through: the scene has none."));
        return false;
    }
    m_held = true;
    m_inDepth = pen.modifiers & Qt::AltModifier;
    m_from = m_now = pen.at;
    return true;
}

void StaticCameraTool::move(Pen const& pen)
{
    m_now = pen.at;
}

void StaticCameraTool::release()
{
    m_held = false;
    if (QLineF(m_from, m_now).length() < 1.0)
        return;
    Scene const& scene = document().scene();
    int const camera = scene.cameraIndex();
    if (camera < 0)
        return;
    if (m_inDepth) {
        // Up the view is into the scene (as a layer dragged in depth goes away), two units a pixel.
        document().offsetCamera(camera, QPointF(), -(m_now.y() - m_from.y()) / std::max(zoom(), 1e-6) * 2.0);
        return;
    }
    // The framing follows the pen: from the view to the camera's frame, to the scene, to what the camera hangs from.
    QTransform const toFrame = cameraToView().inverted();
    QTransform const fromCamera = scene.cameraTransform(frame()).inverted();
    int const parent = scene.parentIndex(camera);
    QTransform const intoParent = parent >= 0 ? scene.worldTransform(parent, frame()).inverted() : QTransform();
    auto place = [&](QPointF at) { return intoParent.map(fromCamera.map(toFrame.map(at))); };
    document().offsetCamera(camera, place(m_now) - place(m_from), 0.0);
}

void StaticCameraTool::cancel()
{
    m_held = false;
}

bool StaticCameraTool::paint(QPainter& painter) const
{
    if (inDrawingView())
        return false;
    Scene const& scene = document().scene();
    if (scene.cameraIndex() < 0)
        return true;
    painter.save();
    painter.resetTransform();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPolygonF framing = cameraToView().map(QRectF(0, 0, scene.width, scene.height));
    if (m_held && !m_inDepth)
        framing.translate(m_now - m_from);
    painter.setPen(QPen(QColor(255, 170, 40), 2.0, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawPolygon(framing);
    if (m_held) {
        painter.setPen(QPen(QColor(255, 170, 40), 1.4));
        painter.drawLine(m_from, m_now);
    }
    painter.restore();
    return true;
}
