// Eclipse - one exact, image-only history step for a verified prepared Storyboard reference.
#include "model/document/Commands.h"
#include "model/scene/SceneWriteParts.h"

#include <QColorSpace>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr int maxFrames = 120, maxSide = 4096, maxLayers = 2048;
constexpr qint64 maxFramePixels = 4 * 1024 * 1024, maxPixels = 32 * 1024 * 1024;
constexpr qint64 maxPictureHistory = 256 * 1024 * 1024;

bool ordinaryImage(QImage const& image, QSize size)
{
    auto const format = image.format();
    auto const profile = image.colorSpace();
    return image.size() == size && image.devicePixelRatio() == 1.0
        && (format == QImage::Format_ARGB32 || format == QImage::Format_ARGB32_Premultiplied
            || format == QImage::Format_RGBA8888 || format == QImage::Format_RGBA8888_Premultiplied)
        && (!profile.isValid() || profile == QColorSpace::SRgb);
}

bool preparedShape(Layer const& layer, QSize size, int length)
{
    if (!layer.holdsDrawings() || !layer.bitmap || !layer.locked
        || layer.drawings.size() != length || layer.cells.size() != length
        || layer.embeddedPivot < Layer::PivotNotUsed || layer.embeddedPivot > Layer::PivotOnParentPeg
        || layer.antialiasing < Layer::AntialiasLow || layer.antialiasing > Layer::AntialiasVeryHigh
        || !std::isfinite(layer.antialiasExponent) || layer.antialiasExponent <= 0.0
        || layer.blend != Layer::BlendNormal || layer.pointDeformer.kind != PointDeformer::None)
        return false;

    // Compare the ordinary serialized layer properties with the shape created by Prepare, but
    // do not serialize any art or walk dependent content. Colour management and pose matter;
    // display labels, benign view flags and inert new-layer defaults do not identify a reference.
    if (!layer.keys.isEmpty() || !layer.morphs.isEmpty() || !layer.effects.isEmpty()
        || !layer.bones.isEmpty() || !layer.warp.isEmpty() || !layer.quad.isEmpty()
        || !layer.customAttributes.isEmpty() || !layer.published.isEmpty() || !layer.metadata.isEmpty()
        || !layer.paletteOverrides.isEmpty() || !layer.frameMarks.isEmpty() || !layer.keyExposures.isEmpty()
        || !layer.soundFile.isEmpty() || !layer.lipsync.isEmpty() || !layer.soundFrames.isEmpty()
        || !layer.soundClips.isEmpty() || !layer.soundEffects.isEmpty() || !layer.notes.isEmpty()
        || !layer.ink.isEmpty() || !layer.pictures.isEmpty() || !layer.influences.isEmpty()
        || !layer.trackers.isEmpty() || !layer.pointDeformer.points.isEmpty() || !layer.pointDeformer.groups.isEmpty()
        || !layer.constraint.anchors.isEmpty() || !layer.constraint.rest.isEmpty()
        || !layer.skin.isEmpty() || !layer.links.isEmpty() || !layer.drivers.isEmpty())
        return false;
    Layer ordinary;
    ordinary.bitmap = true;
    ordinary.locked = true;
    ordinary.pivot = QPointF(size.width() / 2.0, size.height() / 2.0);
    ordinary.colourSpace = QStringLiteral("sRGB");
    Layer attributes = layer;
    attributes.drawings.clear();
    attributes.cells.clear();
    attributes.id = 0;
    attributes.name.clear();
    attributes.visible = true;
    attributes.trackColor = QColor();
    attributes.tagged = attributes.thumbnails = attributes.collapsed = attributes.columnCollapsed = attributes.columnHidden = false;
    attributes.columnWidth = 0;
    attributes.nodePlaced = false;
    attributes.nodeThumb = 0;
    attributes.animatable = ordinary.animatable;
    attributes.embeddedPivot = ordinary.embeddedPivot;
    attributes.separatePosition = ordinary.separatePosition;
    attributes.separateScale = ordinary.separateScale;
    attributes.antialiasing = ordinary.antialiasing;
    attributes.antialiasExponent = ordinary.antialiasExponent;
    QJsonObject images;
    QHash<qint64, QString> imageKeys;
    if (scene_write::layerToJson(attributes, {}, images, imageKeys) != scene_write::layerToJson(ordinary, {}, images, imageKeys))
        return false;

    QSet<quint64> unique;
    for (int i = 0; i < length; ++i) {
        auto const& d = layer.drawings[i];
        if (layer.cells[i] != i || !d.editIdentity || unique.contains(d.editIdentity)
            || d.pictures.size() != 1 || d.pinned || !d.set.isEmpty() || !d.model.isEmpty()
            || !d.scanInfo.isEmpty() || !d.rig.isEmpty() || d.pivotSet || !d.trace.isIdentity() || d.mark != Drawing::NoMark)
            return false;
        unique.insert(d.editIdentity);
        for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet)
            if (!d.fillsOf(sheet).isEmpty() || !d.strokesOf(sheet).isEmpty())
                return false;
        auto const& p = d.pictures.first();
        if (!p.painted || p.sheet != Drawing::LineSheet || !p.file.isEmpty() || p.linked || p.ownProfile
            || !p.colourSpace.isEmpty() || p.sourceFrame || !p.placement.isIdentity() || !p.clip.isEmpty()
            || p.hidden || p.locked || p.order != -1 || p.size != size || !ordinaryImage(p.image, size))
            return false;
    }
    return true;
}

struct PicturePatch {
    int localFrame = 0;
    quint64 drawingIdentity = 0;
    QImage before, after;
};
} // namespace

class StoryboardReferencePicturesCommand final : public QUndoCommand {
public:
    StoryboardReferencePicturesCommand(Document& document, int layerId, QVector<PicturePatch> patches, qint64 bytes)
        : QUndoCommand(Document::tr("Update Storyboard Reference Pictures")), m_doc(document),
          m_layerId(layerId), m_patches(std::move(patches)), m_bytes(bytes) {}
    qint64 bytes() const { return m_bytes; }
    void redo() override { replace(true); }
    void undo() override { replace(false); }

private:
    void replace(bool applying)
    {
        auto const& scene = m_doc.m_scene;
        int const at = scene.layerIndex(m_layerId);
        if (at < 0)
            return;
        auto const& layer = scene.layers[at];
        // Validate every target before changing any. Undo/redo normally restores these exact
        // runtime identities and shared image objects, also across subsequent scene-state edits.
        for (auto const& patch : m_patches) {
            int const frame = patch.localFrame;
            if (layer.drawingAt(frame) != frame || frame >= layer.drawings.size())
                return;
            auto const& drawing = layer.drawings[frame];
            if (drawing.editIdentity != patch.drawingIdentity || drawing.pictures.size() != 1
                || drawing.pictures.first().image.cacheKey() != (applying ? patch.before : patch.after).cacheKey())
                return;
        }
        auto& edit = m_doc.m_scene.layers[at];
        for (auto const& patch : m_patches)
            edit.drawings[patch.localFrame].pictures.first().image = applying ? patch.after : patch.before;
        emit m_doc.changed();
    }
    Document& m_doc;
    int m_layerId;
    QVector<PicturePatch> m_patches;
    qint64 m_bytes;
};

Document::StoryboardReferenceTarget Document::inspectStoryboardReference(int layerId) const
{
    auto const refuse = [](QString issue) {
        StoryboardReferenceTarget target;
        target.issue = std::move(issue);
        return target;
    };
    if (insideSymbol() || !m_editGroups.isEmpty() || !m_editKey.isEmpty())
        return refuse(tr("Finish the current edit and return to the main scene before updating reference pictures."));
    if (layerId <= 0)
        return refuse(tr("Select the exact locked Storyboard reference layer in the Timeline."));
    if (m_undo.canRedo() || (m_undo.undoLimit() && m_undo.count() >= m_undo.undoLimit()))
        return refuse(tr("This update would discard existing history. No pictures were changed."));
    auto const& scene = m_scene;
    auto const size = QSize(scene.width, scene.height);
    int const count = scene.frameCount();
    qint64 const pixels = qint64(size.width()) * size.height();
    if (scene.layers.size() > maxLayers || count < 1 || count > maxFrames
        || size.width() < 1 || size.height() < 1 || size.width() > maxSide || size.height() > maxSide
        || pixels > maxFramePixels || pixels * count > maxPixels || !std::isfinite(scene.fps) || scene.fps <= 0.0)
        return refuse(tr("This scene is outside the supported reference size or frame range."));
    if (!scene.graph.nodes.isEmpty() || !scene.graph.cables.isEmpty() || scene.display
        || (scene.colourManaged && (scene.workingSpace != QLatin1String("sRGB") || !scene.palettesInSrgb)))
        return refuse(tr("Update requires the ordinary sRGB layer stack, without a custom display graph."));

    QSet<int> ids;
    int selected = -1, candidates = 0;
    for (int at = 0; at < scene.layers.size(); ++at) {
        auto const& layer = scene.layers[at];
        if (layer.id <= 0 || ids.contains(layer.id))
            return refuse(tr("Layer identities in this scene cannot be resolved uniquely."));
        ids.insert(layer.id);
        // No rendering or dependency loading. References used as a matte, a transform
        // parent or part of a custom rig are not standalone prepared pictures.
        if (layer.parent == layerId || !layer.effects.isEmpty()
            || !layer.constraint.anchors.isEmpty() || !layer.drivers.isEmpty())
            return refuse(tr("This scene has layer or effect dependencies outside the supported standalone reference."));
        if (preparedShape(layer, size, count)) {
            ++candidates;
            if (layer.id == layerId)
                selected = at;
        }
    }
    if (selected < 0 || !scene.layers[selected].visible)
        return refuse(tr("Select the exact unchanged, locked Storyboard bitmap layer. It must have one embedded picture at each scene frame, from local frame 1."));
    if (candidates != 1)
        return refuse(tr("More than one layer has the prepared reference structure. Nothing was changed; the target is not unique."));
    if (!scene.controllers.isEmpty())
        return refuse(tr("Scenes with custom controllers are not supported by this picture update."));

    auto const& layer = scene.layers[selected];
    StoryboardReferenceTarget target;
    target.layerId = layerId;
    target.layerName = layer.name;
    target.size = size;
    target.fps = scene.fps;
    target.identities.reserve(count);
    target.images.reserve(count);
    for (auto const& d : layer.drawings) {
        target.identities.append(d.editIdentity);
        target.images.append(d.pictures.first().image);
    }
    return target;
}

QString Document::replaceStoryboardReferencePictures(StoryboardReferenceTarget const& reviewed, QVector<QImage> const& replacements)
{
    auto const target = inspectStoryboardReference(reviewed.layerId);
    if (!target.issue.isEmpty())
        return target.issue;
    if (!reviewed.issue.isEmpty() || target.size != reviewed.size || target.fps != reviewed.fps
        || target.identities != reviewed.identities || target.images.size() != reviewed.images.size()
        || replacements.size() != target.images.size())
        return tr("The reference changed after review. Reopen the update.");
    QVector<PicturePatch> patches;
    qint64 bytes = 0;
    for (int i = 0; i < target.images.size(); ++i) {
        auto const& before = target.images[i];
        if (before.cacheKey() != reviewed.images[i].cacheKey())
            return tr("The reference changed after review. Reopen the update.");
        auto const& after = replacements[i];
        if (after.isNull())
            continue;
        if (!ordinaryImage(after, target.size))
            return tr("A replacement picture is not an intact, native-size 8-bit sRGB image.");
        auto const a = before.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        auto const b = after.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (a.isNull() || b.isNull() || a == b)
            return tr("Could not verify an actual difference in a replacement picture. No pictures were changed.");
        bytes += before.sizeInBytes() + after.sizeInBytes();
        patches.append({i, target.identities[i], before, after});
    }
    if (patches.isEmpty())
        return tr("The two revisions have no different pictures. Nothing was changed.");
    qint64 total = bytes;
    for (int i = 0; i < m_undo.count(); ++i)
        if (auto const* step = dynamic_cast<StoryboardReferencePicturesCommand const*>(m_undo.command(i)))
            total += step->bytes();
    if (total > maxPictureHistory)
        return tr("This update would exceed the reference picture history budget. No earlier edit was removed.");

    pushUndo(new StoryboardReferencePicturesCommand(*this, target.layerId, std::move(patches), bytes));
    return {};
}
