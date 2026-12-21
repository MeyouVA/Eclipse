// Eclipse - audition and replace only the layers of an existing Storyboard panel.
#include "board/model/BoardDocument.h"
#include "board/model/BoardProjectJson.h"
#include "model/scene/SceneWriteParts.h"

#include <QColorSpace>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <utility>

namespace {

bool protectedLayer(BoardLayer const& layer)
{
    auto const locked = [](auto const& item) { return item.locked; };
    Drawing const& art = layer.drawing;
    if (layer.locked || std::any_of(art.pictures.cbegin(), art.pictures.cend(), locked))
        return true;
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        auto const& strokes = art.strokesOf(sheet);
        auto const& fills = art.fillsOf(sheet);
        if (std::any_of(strokes.cbegin(), strokes.cend(), locked)
            || std::any_of(fills.cbegin(), fills.cend(), locked))
            return true;
    }
    return false;
}

QJsonObject vectorAndPlacement(Drawing const& drawing)
{
    // The images are compared directly; do not encode them to detect a no-op.
    QJsonObject unusedImages;
    QHash<qint64, QString> represented;
    for (auto const& picture : drawing.pictures)
        represented.insert(picture.image.cacheKey(), QStringLiteral("in-memory image"));
    return scene_write::drawingToJson(drawing, {}, unusedImages, represented);
}

bool sameLayers(QVector<BoardLayer> const& a, QVector<BoardLayer> const& b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        auto const& left = a[i];
        auto const& right = b[i];
        auto const& first = left.drawing.pictures;
        auto const& second = right.drawing.pictures;
        if (left.name != right.name || left.kind != right.kind || left.visible != right.visible
            || left.locked != right.locked || first.size() != second.size())
            return false;
        for (qsizetype j = 0; j < first.size(); ++j) {
            auto const& l = first[j].image;
            auto const& r = second[j].image;
            if (l != r || l.colorSpace() != r.colorSpace() || l.dotsPerMeterX() != r.dotsPerMeterX()
                || l.dotsPerMeterY() != r.dotsPerMeterY() || l.devicePixelRatio() != r.devicePixelRatio())
                return false;
        }
        if (vectorAndPlacement(left.drawing) != vectorAndPlacement(right.drawing))
            return false;
    }
    return true;
}

bool fitsEmbeddedArt(BoardProject const& project, int shot, int panel, QVector<BoardLayer> const& replacement)
{
    qint64 remaining = BoardProjectJson::maxEmbeddedImagesBytes;
    QSet<qint64> counted;
    auto const count = [&](QVector<BoardLayer> const& layers) {
        for (auto const& layer : layers)
            for (auto const& picture : layer.drawing.pictures) {
                qint64 const key = picture.image.cacheKey();
                if (counted.contains(key))
                    continue;
                counted.insert(key);
                remaining -= picture.image.sizeInBytes();
                if (remaining < 0)
                    return false;
            }
        return true;
    };
    if (!count(project.library))
        return false;
    for (int s = 0; s < project.shots.size(); ++s)
        for (int p = 0; p < project.shots[s].panels.size(); ++p)
            if (!count(s == shot && p == panel ? replacement : project.shots[s].panels[p].layers))
                return false;
    return true;
}

QString artworkProblem(BoardPanel const& item)
{
    if (!BoardDocument::canPickUpPanel(item))
        return BoardDocument::tr("The current panel and pickup must contain self-contained editable artwork.");
    if (BoardDocument::panelPickupWeight(item) < 0)
        return BoardDocument::tr("The current panel or pickup exceeds the temporary artwork limit.");
    for (auto const& layer : item.layers) {
        Drawing const& art = layer.drawing;
        if (!art.rig.isEmpty())
            return BoardDocument::tr("Artwork with drawing rigs cannot be auditioned or replaced.");
        for (auto const& p : art.pictures) {
            auto const pixels = p.image.pixelFormat();
            if (p.ownProfile || !p.colourSpace.isEmpty() || p.image.depth() > 32 || p.image.format() == QImage::Format_Grayscale16
                || std::max({pixels.redSize(), pixels.greenSize(), pixels.blueSize(), pixels.alphaSize()}) > 8
                || (p.image.colorSpace().isValid() && p.image.colorSpace() != QColorSpace(QColorSpace::SRgb)))
                return BoardDocument::tr("Audition supports embedded 8-bit artwork without special colour profiles.");
        }
        auto const texture = [](auto const& mark) { return mark.texture != 0; };
        for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
            auto const& fills = art.fillsOf(sheet);
            auto const& strokes = art.strokesOf(sheet);
            if (std::any_of(fills.cbegin(), fills.cend(), texture) || std::any_of(strokes.cbegin(), strokes.cend(), texture))
                return BoardDocument::tr("Textured ink is not self-contained for this artwork audition.");
        }
    }
    return {};
}

} // namespace

// Use a conservative in-memory charge, not encoded image size, before retaining or rendering a pickup.
qint64 BoardDocument::panelPickupWeight(BoardPanel const& panel)
{
    if (panel.layers.size() > 48)
        return -1;
    constexpr qint64 panelBudget = 32 * 1024 * 1024;
    qint64 remaining = panelBudget;
    auto const take = [&](qsizetype count, qint64 unit) {
        if (count < 0 || count > remaining / unit)
            return false;
        remaining -= count * unit;
        return true;
    };
    auto const string = [&](QString const& value) { return take(value.size(), sizeof(QChar)); };
    auto const line = [&](Stroke const& stroke) {
        return take(stroke.points.size(), sizeof(StrokePoint)) && take(stroke.thickness.size(), sizeof(ThicknessPoint))
            && string(stroke.label);
    };
    if (!string(panel.name) || !take(panel.layers.size(), sizeof(BoardLayer))
        || !take(panel.camera.size(), sizeof(BoardCameraKey)) || !take(panel.captions.size(), sizeof(Storyboard::Caption)))
        return -1;
    for (auto const& caption : panel.captions)
        if (!string(caption.field) || !string(caption.text))
            return -1;
    for (auto const& layer : panel.layers) {
        auto const& art = layer.drawing;
        if (!string(layer.name) || !string(art.name) || !string(art.set) || !string(art.scanInfo)
            || !take(art.rig.size(), sizeof(QPointF)) || !take(art.pictures.size(), sizeof(Picture)))
            return -1;
        for (auto const& picture : art.pictures) {
            if (!take(picture.image.sizeInBytes(), 1) || !string(picture.file) || !string(picture.label)
                || !string(picture.colourSpace) || !take(picture.clip.size(), sizeof(QPolygonF)))
                return -1;
            for (auto const& polygon : picture.clip)
                if (!take(polygon.size(), sizeof(QPointF)))
                    return -1;
        }
        for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
            auto const& strokes = art.strokesOf(sheet);
            auto const& fills = art.fillsOf(sheet);
            if (!take(strokes.size(), sizeof(Stroke)) || !take(fills.size(), sizeof(Fill)))
                return -1;
            for (auto const& stroke : strokes)
                if (!line(stroke))
                    return -1;
            for (auto const& fill : fills) {
                if (!string(fill.label) || !string(fill.text) || !string(fill.textFont)
                    || !take(fill.outlines.size(), sizeof(QPolygonF)) || !take(fill.contours.size(), sizeof(Stroke)))
                    return -1;
                for (auto const& polygon : fill.outlines)
                    if (!take(polygon.size(), sizeof(QPointF)))
                        return -1;
                for (auto const& contour : fill.contours)
                    if (!line(contour))
                        return -1;
            }
        }
    }
    return panelBudget - remaining;
}

QString BoardDocument::panelArtworkReplacementBlock(int shot, int panel, BoardPanel const& pickup) const
{
    auto const* current = this->panel(shot, panel);
    if (m_path.isEmpty() || !current)
        return tr("Choose an existing panel to replace its artwork.");
    auto const& scene = m_project.shots[shot];
    if (shot > 0 && panel == 0 && std::min(current->length, scene.dissolve) > 1)
        return tr("The target artwork is used by an incoming dissolve. Choose a panel without an affected transition.");
    if (panel + 1 == scene.panels.size() && shot + 1 < m_project.shots.size()) {
        auto const& following = m_project.shots[shot + 1];
        if (!following.panels.isEmpty() && std::min(following.panels.first().length, following.dissolve) > 1)
            return tr("The target artwork is used by the next scene's dissolve. Choose a panel without an affected transition.");
    }
    if (QString const reason = artworkProblem(*current); !reason.isEmpty())
        return reason;
    if (QString const reason = artworkProblem(pickup); !reason.isEmpty())
        return reason;
    if (sameLayers(current->layers, pickup.layers))
        return tr("This panel already has the exact picked artwork.");
    if (std::any_of(current->layers.cbegin(), current->layers.cend(), protectedLayer))
        return tr("The target has locked artwork. Unlock it deliberately or choose another panel.");
    if (!fitsEmbeddedArt(m_project, shot, panel, pickup.layers))
        return tr("The replacement would exceed the board's embedded image limit.");
    return {};
}

bool BoardDocument::replacePanelArtwork(int shot, int panel, BoardPanel const& pickup, QString* error)
{
    if (QString const blocked = panelArtworkReplacementBlock(shot, panel, pickup); !blocked.isEmpty()) {
        if (error)
            *error = blocked;
        return false;
    }
    auto layers = pickup.layers;
    for (auto& layer : layers) {
        layer.drawing.editIdentity = nextDrawingIdentity();
        layer.drawing.renewPointIdentities();
    }
    applyPanelArtwork(shot, panel, std::move(layers));
    return true;
}
