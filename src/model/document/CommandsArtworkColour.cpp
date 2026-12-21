// Eclipse - review and rebind solid colours on an exact owned vector selection.
#include "model/document/CommandsPrivate.h"

#include <algorithm>
#include <utility>

namespace {

constexpr int maxObjects = 16384;

struct ColourPlan {
    Document::ArtworkColourReview review;
    QHash<int, QVector<DrawingObjects::Ref>> matches;
    QHash<int, QColor> solid;
};

ColourPlan refuse(QString const& why)
{
    ColourPlan p;
    p.review.issue = why;
    return p;
}

bool usesDrawingTiming(Effect const& effect)
{
    return effect.enabled && (effect.type == Effect::HoldTiming || effect.type == Effect::Retime || effect.type == Effect::Loop);
}

ColourPlan inspect(Scene const& scene, Document::ArtworkColourSelection const& choice, bool insideSymbol)
{
    if (insideSymbol || choice.layerId <= 0 || choice.frame < 0 || choice.frame >= scene.frameCount() || choice.objects.isEmpty())
        return refuse(Document::tr("Select vector artwork in an editable drawing in the main scene."));
    if (choice.objects.size() > maxObjects)
        return refuse(Document::tr("Select up to %1 artwork objects at a time.").arg(maxObjects));
    int const layerIndex = scene.layerIndex(choice.layerId);
    if (layerIndex < 0 || std::count_if(scene.layers.cbegin(), scene.layers.cend(), [&](Layer const& l) { return l.id == choice.layerId; }) != 1)
        return refuse(Document::tr("The selected drawing no longer has an exact owning layer."));
    Layer const& layer = scene.layers[layerIndex];
    if (!scene.shows(layerIndex) || !scene.inDisplay(layerIndex))
        return refuse(Document::tr("Show the layer before replacing colours on it."));
    QSet<int> visited;
    for (int at = layerIndex; at >= 0;) {
        Layer const& ancestor = scene.layers[at];
        if (ancestor.locked)
            return refuse(Document::tr("Unlock the drawing layer and its parents before replacing colours."));
        if (visited.contains(at) || visited.size() >= 256)
            return refuse(Document::tr("The selected drawing has an invalid layer hierarchy."));
        visited.insert(at);
        at = scene.parentIndex(at);
        if (at < 0 && ancestor.parent > 0)
            return refuse(Document::tr("The selected drawing has an invalid layer hierarchy."));
    }
    if (layer.kind != Layer::DrawingLayer || layer.showsSymbol() || layer.bitmap)
        return refuse(Document::tr("Replace Selected Artwork Colour works on vector drawings, not bitmap layers or symbols."));
    if (layer.cloneGroup || layer.syncGroup || !layer.morphs.isEmpty() || std::any_of(layer.effects.cbegin(), layer.effects.cend(), usesDrawingTiming))
        return refuse(Document::tr("Use a drawing without cloned or synced artwork, morphs, or drawing-timing effects."));
    int const drawingIndex = layer.drawingAt(choice.frame);
    if (drawingIndex < 0 || drawingIndex >= layer.drawings.size() || !choice.drawingIdentity
        || layer.drawings[drawingIndex].editIdentity != choice.drawingIdentity)
        return refuse(Document::tr("The selected drawing changed. Select its artwork again."));
    Drawing const& drawing = layer.drawings[drawingIndex];
    if (!drawing.model.isEmpty() || std::any_of(drawing.pictures.cbegin(), drawing.pictures.cend(), [](Picture const& p) { return p.linked; }))
        return refuse(Document::tr("Drawings with linked pictures or 3D models are not supported."));

    ColourPlan plan;
    plan.review.layer = layerIndex;
    plan.review.drawing = drawingIndex;
    plan.review.framesUsingDrawing = int(std::count(layer.cells.cbegin(), layer.cells.cend(), drawingIndex));

    QHash<int, int> swatchRows;
    auto const overrides = scene.overridesOf(layerIndex);
    for (int i = 0; i < scene.palette.size(); ++i) {
        Swatch const& swatch = scene.palette[i];
        if (swatchRows.contains(swatch.id))
            return refuse(Document::tr("The scene has duplicate swatch identities. No colours were changed."));
        swatchRows.insert(swatch.id, i);
        if (swatch.id < 0 || swatch.palette < 0 || swatch.palette >= scene.paletteNames.size()
            || swatch.kind != Swatch::Solid || swatch.isTexture() || swatch.cloneOf || overrides.contains(swatch.id)
            || !swatch.color.isValid() || !swatch.color.alpha() || !scene.paletteLink(swatch.palette).isEmpty())
            continue;
        if (int const owner = scene.paletteOwner(swatch.palette); owner != 0 && owner != layer.id)
            continue;
        plan.solid.insert(swatch.id, swatch.color);
        plan.review.destinations.append(swatch.id);
    }
    QSet<quint64> seen;
    QHash<int, Document::ArtworkColourUse> counts;
    for (auto const& ref : choice.objects) {
        if (ref.kind < DrawingObjects::Ref::PictureKind || ref.kind > DrawingObjects::Ref::StrokeKind || !DrawingObjects::valid(drawing, ref))
            return refuse(Document::tr("The artwork selection changed. Select it again before replacing colours."));
        int const sheet = ref.kind == DrawingObjects::Ref::PictureKind ? DrawingObjects::kBeneath : ref.sheet;
        quint64 const identity = (quint64(sheet + 1) << 36) | (quint64(ref.kind + 1) << 32) | quint32(ref.index);
        if (seen.contains(identity))
            continue;
        seen.insert(identity);
        int id = Scene::kNoSwatch;
        bool const stroke = ref.kind == DrawingObjects::Ref::StrokeKind;
        if (ref.kind != DrawingObjects::Ref::PictureKind && layer.sheetShown(ref.sheet) && DrawingObjects::pickable(drawing, ref)) {
            if (stroke) {
                Stroke const& mark = drawing.strokesOf(ref.sheet)[ref.index];
                if (mark.width > 0.0f && !mark.link && !mark.texture && !mark.gradPlaced)
                    id = mark.swatch;
            } else {
                Fill const& mark = drawing.fillsOf(ref.sheet)[ref.index];
                if (!mark.link && !mark.follows && !mark.texture && !mark.gradPlaced && mark.text.isEmpty())
                    id = mark.swatch;
            }
        }
        if (!plan.solid.contains(id) || scene.palette[swatchRows.value(id)].isProtected) {
            ++plan.review.skipped;
            continue;
        }
        auto& count = counts[id];
        count.swatch = id;
        if (stroke)
            ++count.strokes;
        else
            ++count.fills;
        plan.matches[id].append(ref);
    }

    for (int id : std::as_const(plan.review.destinations))
        if (counts.contains(id))
            plan.review.sources.append(counts.value(id));
    if (plan.review.sources.isEmpty())
        return refuse(Document::tr("The selection has no visible, unlocked vector marks using an eligible solid local swatch."));
    if (plan.review.destinations.size() < 2)
        return refuse(Document::tr("The scene needs a second eligible solid local swatch to use for replacement."));
    return plan;
}

} // namespace

Document::ArtworkColourReview Document::inspectArtworkColour(ArtworkColourSelection const& choice) const
{
    return inspect(m_scene, choice, insideSymbol()).review;
}

bool Document::replaceArtworkColour(ArtworkColourSelection const& choice, int source, int destination)
{
    if (source == destination)
        return false;
    ColourPlan const plan = inspect(m_scene, choice, insideSymbol());
    if (!plan.review.issue.isEmpty() || !plan.matches.contains(source) || !plan.solid.contains(destination))
        return false;

    Scene after = m_scene;
    auto& drawing = after.layers[plan.review.layer].drawings[plan.review.drawing];
    QColor const fallback = plan.solid.value(destination);
    for (auto const& ref : plan.matches.value(source)) {
        if (ref.kind == DrawingObjects::Ref::StrokeKind) {
            Stroke& mark = drawing.strokesOf(ref.sheet)[ref.index];
            mark.swatch = destination;
            mark.color = fallback;
        } else {
            Fill& mark = drawing.fillsOf(ref.sheet)[ref.index];
            mark.swatch = destination;
            mark.color = fallback;
        }
    }
    // A colour binding does not need timing, geometry, clone or joint normalization.
    pushUndo(new SceneStateCommand(this, m_scene, std::move(after), tr("Replace Selected Artwork Colour")));
    return true;
}
