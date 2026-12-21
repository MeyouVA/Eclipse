// Eclipse - one optional frozen output-space guide, drawn only by the live Camera.
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QPainter>

#include <algorithm>
#include <utility>

bool Canvas::registrationGuideContext() const
{
    return !m_drawingView && !m_planeView && !m_playing && !m_showSnapshot && m_viewMode == ViewNormal
        && !m_document->scene().colourManaged;
}

bool Canvas::setRegistrationGuide(QImage image, int frame)
{
    Scene const& scene = m_document->scene();
    if (!registrationGuideContext() || image.isNull() || image.format() != QImage::Format_ARGB32_Premultiplied
        || image.size() != QSize(scene.width, scene.height) || frame < 0 || frame >= scene.frameCount())
        return false;
    m_registrationGuide = std::move(image);
    m_registrationGuideFrame = frame;
    m_registrationGuideShown = true;
    update();
    return true;
}

void Canvas::setRegistrationGuideShown(bool shown)
{
    if (m_registrationGuide.isNull() || m_registrationGuideShown == shown)
        return;
    m_registrationGuideShown = shown;
    update();
}

void Canvas::setRegistrationGuideOpacity(int percent)
{
    percent = std::clamp(percent, 15, 75);
    if (m_registrationGuide.isNull() || m_registrationGuideOpacity == percent)
        return;
    m_registrationGuideOpacity = percent;
    update();
}

void Canvas::clearRegistrationGuide()
{
    if (m_registrationGuide.isNull())
        return;
    m_registrationGuide = QImage();
    m_registrationGuideFrame = -1;
    m_registrationGuideOpacity = defaultRegistrationGuideOpacity;
    m_registrationGuideShown = false;
    update();
}

void Canvas::paintRegistrationGuide(QPainter& painter, QRectF const& frameRect) const
{
    if (!m_registrationGuideShown || !registrationGuideContext() || m_registrationGuide.size() != frameRect.size().toSize())
        return;
    painter.save();
    // The frozen pixels are already in output coordinates. Apply only the viewport, not the live scene's camera again.
    painter.setTransform(cameraViewTransform());
    painter.setClipRect(frameRect, Qt::IntersectClip);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setOpacity(m_registrationGuideOpacity / 100.0);
    painter.drawImage(frameRect, m_registrationGuide);
    painter.restore();
}
