// Eclipse - aligned Camera render pixels and a bounded, local capture path.
#include "animation/ui/views/CameraFrameComparison.h"

#include "animation/ui/window/MainWindow.h"
#include "canvas/FrameRender.h"
#include "model/scene/Scene.h"

#include <QColorSpace>
#include <QPainter>

#include <algorithm>
#include <utility>

namespace {
constexpr int maximumSide = 4096;
constexpr qint64 maximumPixels = 8 * 1024 * 1024;
constexpr qint64 maximumRasterBytes = 64 * 1024 * 1024;
constexpr qsizetype maximumUnits = 400000;
constexpr QRgb changedColour = qRgb(255, 201, 52);
constexpr QRgb equalColour = qRgb(42, 46, 55);

struct CaptureBudget {
    qsizetype units = maximumUnits;
    qint64 rasterBytes = maximumRasterBytes;

    bool count(qsizetype amount)
    {
        units -= amount;
        return units >= 0;
    }

    QString pictureProblem(Picture const& picture)
    {
        if (picture.linked || picture.image.isNull())
            return MainWindow::tr("Linked or missing pictures are not supported by Camera comparison.");
        QImage const& image = picture.image;
        if (image.depth() > 32 || picture.ownProfile || !picture.colourSpace.isEmpty()
            || (image.colorSpace().isValid() && image.colorSpace() != QColorSpace(QColorSpace::SRgb)))
            return MainWindow::tr("Camera comparison supports embedded 8-bit pictures in ordinary RGB only.");
        rasterBytes -= image.sizeInBytes();
        if (rasterBytes < 0)
            return MainWindow::tr("This scene has too much embedded picture data for a bounded comparison.");
        return {};
    }
};

bool ordinaryLayer(Layer const& layer)
{
    switch (layer.kind) {
    case Layer::DrawingLayer:
    case Layer::Peg:
    case Layer::Camera:
    case Layer::Sound:
    case Layer::ColourCard:
    case Layer::Group:
    case Layer::Annotation:
        return true;
    default:
        return false;
    }
}
} // namespace

QSize WindowFrameComparison::size() const
{
    return frames[frames[0].image.isNull() ? 1 : 0].image.size();
}

bool WindowFrameComparison::hasPair() const
{
    return !frames[0].image.isNull() && !frames[1].image.isNull() && frames[0].image.size() == frames[1].image.size();
}

void WindowFrameComparison::discardMap()
{
    changedPixels = QImage{};
    changedCount = 0;
}

void WindowFrameComparison::clear()
{
    frames = {};
    discardMap();
    wipe = 50;
    changes = false;
}

bool WindowFrameComparison::makeChangeMap()
{
    if (!changedPixels.isNull())
        return true;
    if (!hasPair())
        return false;
    QImage image(size(), QImage::Format_RGB32);
    if (image.isNull())
        return false;
    qsizetype count = 0;
    for (int y = 0; y < image.height(); ++y) {
        auto const* a = reinterpret_cast<QRgb const*>(frames[0].image.constScanLine(y));
        auto const* b = reinterpret_cast<QRgb const*>(frames[1].image.constScanLine(y));
        auto* out = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            bool const different = a[x] != b[x];
            out[x] = different ? changedColour : equalColour;
            count += different;
        }
    }
    changedPixels = std::move(image);
    changedCount = count;
    return true;
}

namespace camera_frame_comparison {

QString captureProblem(Scene const& scene, int frame)
{
    if (scene.width <= 0 || scene.height <= 0 || scene.width > maximumSide || scene.height > maximumSide
        || qint64(scene.width) * scene.height > maximumPixels)
        return MainWindow::tr("Camera comparison supports up to 4096 pixels on either side and 8,388,608 pixels per frame.");
    if (frame < 0 || frame >= scene.frameCount())
        return MainWindow::tr("Choose a frame in the current scene before capturing.");
    if (!scene.graph.nodes.isEmpty() || !scene.graph.cables.isEmpty())
        return MainWindow::tr("Camera comparison currently requires an ordinary layer stack, without a custom node graph.");
    if (scene.colourManaged)
        return MainWindow::tr("Colour-managed renders are not supported by this 8-bit Camera comparison.");
    if (!scene.symbols.isEmpty() || !scene.controllers.isEmpty())
        return MainWindow::tr("Camera comparison currently supports ordinary 2D pegs but not symbols or pose controllers.");
    if (std::any_of(scene.paletteLinks.cbegin(), scene.paletteLinks.cend(), [](QString const& link) { return !link.isEmpty(); }))
        return MainWindow::tr("Camera comparison does not follow linked palettes.");
    QString const complexity = MainWindow::tr("This scene is too complex for a bounded Camera comparison.");
    CaptureBudget budget;
    if (scene.layers.size() > 64 || !budget.count(scene.functions.size()) || !budget.count(scene.palette.size()))
        return complexity;
    for (FunctionColumn const& function : scene.functions) {
        if (function.kind != FunctionColumn::Bezier && function.kind != FunctionColumn::Ease && function.kind != FunctionColumn::VeloBased)
            return MainWindow::tr("Expression-driven and 3D function columns are not supported by Camera comparison.");
        if (!budget.count(function.curve.keys.size()) || !budget.count(function.velocity.keys.size()))
            return complexity;
    }
    for (Swatch const& swatch : scene.palette) {
        if (swatch.isTexture())
            return MainWindow::tr("Texture swatches and pencil textures are not supported by Camera comparison.");
        if (!budget.count(swatch.stops.size()))
            return complexity;
    }

    for (Layer const& layer : scene.layers) {
        if (!ordinaryLayer(layer) || layer.symbolId || !layer.bones.isEmpty() || layer.hasWarp() || !layer.quad.isEmpty()
            || layer.constraint.kind != Constraint::None || layer.pointDeformer.any() || !layer.morphs.isEmpty() || layer.glue)
            return MainWindow::tr("Camera comparison currently supports ordinary 2D artwork and pegs, without special layer rigs.");
        // Following several driven layers recursively can multiply the work within one frame.
        if (!layer.drivers.isEmpty())
            return MainWindow::tr("Pose drivers are not supported by this Camera comparison.");
        if (!layer.effects.isEmpty() || layer.blend != Layer::BlendNormal || layer.antialiasing == Layer::AntialiasVeryHigh
            || layer.antialiasExponent != 1.0 || layer.tileHorizontal || layer.tileVertical)
            return MainWindow::tr("Camera comparison does not run layer effects, special blends, extra antialiasing passes, or tiled pictures.");
        if (!layer.colourSpace.isEmpty())
            return MainWindow::tr("Per-layer colour conversions are not supported by this 8-bit Camera comparison.");
        if (!budget.count(layer.keys.size()) || !budget.count(layer.drawings.size()) || !budget.count(layer.links.size())
            || !budget.count(layer.paletteOverrides.size()))
            return complexity;
        for (Keyframe const& key : layer.keys)
            if (!budget.count(key.pose.points.size()) || !budget.count(key.curves.size()))
                return complexity;
        for (Drawing const& drawing : layer.drawings) {
            if (!drawing.model.isEmpty() || !drawing.rig.isEmpty())
                return MainWindow::tr("Camera comparison does not read models or evaluate drawing rigs.");
            if (!budget.count(drawing.pictures.size()))
                return complexity;
            for (Picture const& picture : drawing.pictures) {
                if (QString const reason = budget.pictureProblem(picture); !reason.isEmpty())
                    return reason;
                if (!budget.count(picture.clip.size()))
                    return complexity;
                for (QPolygonF const& polygon : picture.clip)
                    if (!budget.count(polygon.size()))
                        return complexity;
            }
            for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
                if (!budget.count(drawing.fillsOf(sheet).size()) || !budget.count(drawing.strokesOf(sheet).size()))
                    return complexity;
                for (Fill const& fill : drawing.fillsOf(sheet)) {
                    if (fill.texture)
                        return MainWindow::tr("Texture swatches and pencil textures are not supported by Camera comparison.");
                    if (!budget.count(fill.outlines.size()) || !budget.count(fill.contours.size()))
                        return complexity;
                    for (Stroke const& contour : fill.contours)
                        if (!budget.count(contour.points.size()) || !budget.count(contour.thickness.size()))
                            return complexity;
                    for (QPolygonF const& polygon : fill.outlines)
                        if (!budget.count(polygon.size()))
                            return complexity;
                }
                for (Stroke const& stroke : drawing.strokesOf(sheet)) {
                    if (stroke.texture)
                        return MainWindow::tr("Texture swatches and pencil textures are not supported by Camera comparison.");
                    if (!budget.count(stroke.points.size()) || !budget.count(stroke.thickness.size()))
                        return complexity;
                }
            }
        }
    }

    for (int i = 0; i < scene.layers.size(); ++i)
        if (scene.enabled(i) && (scene.turned(i, frame) || scene.compositesGroup(i, frame)))
            return MainWindow::tr("Turned planes and composited groups are not supported by Camera comparison.");
    return {};
}

QImage captureFrame(Scene const& scene, int frame, QString& problem)
{
    problem = captureProblem(scene, frame);
    if (!problem.isEmpty())
        return {};
    QSize const size(scene.width, scene.height);
    QImage rendered = FrameRender::frame(scene, frame, size);
    if (rendered.isNull() || rendered.size() != size || rendered.format() != QImage::Format_ARGB32_Premultiplied) {
        problem = MainWindow::tr("This frame could not be captured as an 8-bit Camera render. Previous captures were not changed.");
        return {};
    }
    return rendered;
}

Preview::Preview(WindowFrameComparison const& comparison, QWidget* parent)
    : QWidget(parent), m_comparison(comparison)
{
    setObjectName(QStringLiteral("CameraFrameComparisonImage"));
    setAccessibleName(MainWindow::tr("Aligned Camera render comparison"));
    setAccessibleDescription(MainWindow::tr("Use the wipe slider or Changed pixels view to inspect the two captured frames."));
    setMinimumSize(124, 104);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QImage checker(20, 20, QImage::Format_RGB32);
    checker.fill(QColor(79, 85, 96));
    {
        QPainter painter(&checker);
        painter.fillRect(0, 0, 10, 10, QColor(60, 65, 75));
        painter.fillRect(10, 10, 10, 10, QColor(60, 65, 75));
    }
    m_checker = QBrush(checker);
}

void Preview::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().brush(QPalette::Base));
    QSize const source = m_comparison.size();
    QRectF const room = QRectF(rect()).adjusted(2, 2, -2, -2);
    if (source.isEmpty() || room.isEmpty()) {
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(room, Qt::AlignCenter | Qt::TextWordWrap, MainWindow::tr("Capture A or B to see a frozen render."));
        return;
    }

    double const zoom = std::min(room.width() / source.width(), room.height() / source.height());
    QSizeF const fit = QSizeF(source) * zoom;
    QRectF const target(room.center() - QPointF(fit.width() / 2.0, fit.height() / 2.0), fit);
    painter.fillRect(target, m_checker);
    painter.translate(target.topLeft());
    painter.scale(zoom, zoom);

    auto const& a = m_comparison.frames[0].image;
    auto const& b = m_comparison.frames[1].image;
    if (!m_comparison.hasPair()) {
        painter.drawImage(QPoint(0, 0), a.isNull() ? b : a);
        return;
    }
    if (m_comparison.changes && !m_comparison.changedPixels.isNull()) {
        painter.drawImage(QPoint(0, 0), m_comparison.changedPixels);
        return;
    }

    // Clip both images to the same integer column in source space, so alpha never composites one capture over the other.
    int const split = (source.width() * m_comparison.wipe + 50) / 100;
    if (split > 0) {
        painter.save();
        painter.setClipRect(QRect(0, 0, split, source.height()));
        painter.drawImage(QPoint(0, 0), a);
        painter.restore();
    }
    if (split < source.width()) {
        painter.setClipRect(QRect(split, 0, source.width() - split, source.height()));
        painter.drawImage(QPoint(0, 0), b);
    }
}

} // namespace camera_frame_comparison
