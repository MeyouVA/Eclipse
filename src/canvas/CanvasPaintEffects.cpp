// Eclipse - the Camera view: each effect of a layer done to its picture.
#include "canvas/Canvas.h"
#include "model/scene/StrokePrivate.h"
#include <atomic>
#include <QPainter>
#include <QPainterPath>
#include <QHash>
#include <QSet>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include "model/document/Commands.h"
#include "model/geometry/Deform.h"
#include "canvas/PencilTexture.h"
#include "render/effects/Effects.h"
#include "canvas/CanvasPaintShared.h"
#include "canvas/CanvasPaintPrivate.h"
#include "colour/images/DeepPixels.h"

using namespace canvas_paint;

// One effect of a layer done to the picture of the layer alone (`image`): effect `i`, with what painting the layer had to hand.
void Canvas::applyLayerEffect(QImage& image, int i, LayerEffectSpace const& space)
{
    [[maybe_unused]] auto const& [painter, scene, l, frame, sceneToDevice, layer, size, dpr, pixelsPerUnit, pose, paintMatte, symbol] = space;
    Effect const& e = layer.effects[i];
    if (!e.enabled)
        return;
    bool const trucked = e.truckFactor && Effect::trucks(e.type);
    double const amount = layer.effectAmount(i, pose) * (trucked ? scene.truckFactor(l, frame) : 1.0);
    Effects::Context context;
    context.amount = amount;
    context.pixelsPerUnit = pixelsPerUnit;
    context.frame = QTransform::fromScale(dpr, dpr).mapRect(sceneToDevice.mapRect(QRectF(0, 0, scene.width, scene.height)));
    context.at = frame;
    context.fps = scene.fps;
    context.workingSpace = scene.workingSpace;
    context.toDevice = sceneToDevice;
    context.ratio = dpr;
    if (switchedOff(e.type)) {
        // (Switched off in the preferences: the picture goes through as it is.)
    } else if (Effects::apply(image, e, context)) {
        // (One of those done the same way on a layer and as a node.)
    } else if (e.type == Effect::Focus) {
        // Out of focus as far as the layer stands from the depth that is sharp.
        Effects::blur(image, amount * std::abs(scene.depthOf(l, frame) - e.direction) / 100.0 * pixelsPerUnit);
    } else if (e.type == Effect::MotionBlur && !symbol) {
        int const back = std::clamp(int(std::lround(amount)), 0, 60);
        QImage trail(size, Deep::formatFor(painter.device()));
        trail.setDevicePixelRatio(dpr);
        trail.fill(Qt::transparent);
        {
            QPainter tp(&trail);
            tp.setRenderHints(painter.renderHints());
            for (int k = back; k >= 1; --k) {
                int const f = frame - k;
                int const index = f >= 0 ? layer.drawingAt(f) : Layer::kNoDrawing;
                if (index == Layer::kNoDrawing)
                    continue;
                tp.setOpacity(e.value("intensity") * std::pow(1.0 - double(k) / (back + 1), e.value("falloff")));
                tp.setTransform(scene.worldTransform(l, f) * sceneToDevice);
                Pose const then = scene.poseOf(l, f);
                paintDrawingOpaque(tp, scene, Deform::ridden(scene, l, f, Deform::shown(layer.drawings[index], layer, then)), nullptr);
            }
            tp.setOpacity(1.0);
            tp.resetTransform();
            tp.drawImage(0, 0, image);
        }
        image = trail;
    } else if (e.type == Effect::ApplyPeg) {
        // The peg's motion, in the picture's pixels: back to the scene, moved as the peg is, onto the picture again.
        if (int const peg = scene.layerIndex(e.matte); peg >= 0 && peg != l) {
            QTransform const toDevice = sceneToDevice * QTransform::fromScale(dpr, dpr);
            Effects::transformImage(image, toDevice.inverted() * scene.worldTransform(peg, frame) * toDevice);
        }
    } else if (e.type == Effect::ApplyCamera) {
        // The layer's picture seen through another camera instead of the scene's (or moved with it, as with a peg).
        if (int const other = scene.layerIndex(e.matte); other >= 0 && scene.layers[other].kind == Layer::Camera) {
            QTransform const toDevice = sceneToDevice * QTransform::fromScale(dpr, dpr);
            QTransform const camera = scene.cameraTransform(frame);
            QTransform const through = e.cameraViewpoint ? viewedThrough(scene, other, frame) * camera.inverted() : scene.worldTransform(other, frame);
            Effects::transformImage(image, toDevice.inverted() * through * toDevice);
        }
    } else if (e.type == Effect::VariableBlur) {
        int const m = scene.layerIndex(e.matte);
        if (m < 0)
            return;  // no matte: nothing blurred
        QImage where(size, Deep::formatFor(painter.device()));
        where.setDevicePixelRatio(dpr);
        where.fill(Qt::transparent);
        if (int const index = scene.layers[m].drawingAt(frame); index != Layer::kNoDrawing) {
            QPainter mp(&where);
            mp.setRenderHints(painter.renderHints());
            mp.setTransform(scene.worldTransform(m, frame) * sceneToDevice);
            paintMatte(mp, m, index);
        }
        Effects::variableBlur(image, where, amount * pixelsPerUnit, e.value("blackRadius") * pixelsPerUnit, e.flag("keepInside"));
    } else if (e.type == Effect::MatteBlur) {
        int const m = scene.layerIndex(e.matte);
        if (m < 0)
            return;  // no matte: nowhere to blur
        QImage where(size, Deep::formatFor(painter.device()));
        where.setDevicePixelRatio(dpr);
        where.fill(e.invert ? Qt::black : Qt::transparent);
        if (int const index = scene.layers[m].drawingAt(frame); index != Layer::kNoDrawing) {
            QPainter mp(&where);
            mp.setRenderHints(painter.renderHints());
            if (e.invert)
                mp.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            mp.setTransform(scene.worldTransform(m, frame) * sceneToDevice);
            paintMatte(mp, m, index);
        }
        // The change from sharp to blurred soft-edged as well.
        Effects::blur(where, std::max(1.0, amount * pixelsPerUnit / 3.0));
        QImage blurred = image;
        Effects::matteBlurred(blurred, e, amount * pixelsPerUnit);
        {
            QPainter bp(&blurred);
            bp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            bp.drawImage(0, 0, where);
        }
        {
            QPainter ip(&image);
            ip.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            ip.drawImage(0, 0, where);
            ip.setCompositionMode(QPainter::CompositionMode_Plus);
            ip.drawImage(0, 0, blurred);
        }
    } else if (e.type == Effect::Tone || e.type == Effect::Highlight) {
        int const m = scene.layerIndex(e.matte);
        if (m < 0)
            return;  // no matte: nowhere to shade
        QImage where(size, Deep::formatFor(painter.device()));
        where.setDevicePixelRatio(dpr);
        where.fill(Qt::transparent);
        if (int const index = scene.layers[m].drawingAt(frame); index != Layer::kNoDrawing) {
            QPainter mp(&where);
            mp.setRenderHints(painter.renderHints());
            mp.setTransform(scene.worldTransform(m, frame) * sceneToDevice);
            paintMatte(mp, m, index);
        }
        if (e.invert) {
            // Outside the matte: the rest of the picture.
            QImage outside(size, Deep::formatFor(painter.device()));
            outside.setDevicePixelRatio(dpr);
            outside.fill(Qt::black);
            QPainter op(&outside);
            op.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            op.drawImage(0, 0, where);
            op.end();
            where = outside;
        }
        Effects::blur(where, amount * pixelsPerUnit);
        // The layer in the shade (or the light), then only where the matte says, over the layer as it is.
        QImage shaded = image;
        {
            QPainter sp(&shaded);
            sp.setCompositionMode(e.type == Effect::Tone ? QPainter::CompositionMode_Multiply : QPainter::CompositionMode_Screen);
            sp.fillRect(shaded.rect(), QColor(e.color.red(), e.color.green(), e.color.blue()));
            sp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            sp.drawImage(0, 0, image);
            sp.drawImage(0, 0, where);
        }
        QPainter onto(&image);
        onto.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        onto.drawImage(0, 0, shaded);
    } else if (e.type == Effect::Cutter) {
        int const m = scene.layerIndex(e.matte);
        if (m < 0)
            return;  // no matte: nothing is cut
        QImage matte(size, Deep::formatFor(painter.device()));
        matte.setDevicePixelRatio(dpr);
        matte.fill(Qt::transparent);
        int const index = scene.layers[m].drawingAt(frame);
        if (index != Layer::kNoDrawing) {
            QPainter mp(&matte);
            mp.setRenderHints(painter.renderHints());
            mp.setTransform(scene.worldTransform(m, frame) * sceneToDevice);
            paintMatte(mp, m, index);
        }
        QPainter cut(&image);
        cut.setCompositionMode(e.invert ? QPainter::CompositionMode_DestinationOut : QPainter::CompositionMode_DestinationIn);
        cut.drawImage(0, 0, matte);
    }
}
