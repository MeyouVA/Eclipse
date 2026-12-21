// Eclipse - an ordered, atomic binding edit for explicitly chosen drawing/art rows.
#include "model/document/CommandsPrivate.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

using Use = Document::PaletteRemapUse;
using Review = Document::PaletteRemapReview;
constexpr qsizetype maxLayers = 2048, maxSwatches = 32768, maxReviewRows = 2048, maxChoices = 512;

struct Match {
    Use use;
    int layer = -1;
    QVector<int> strokes, fills;
};
struct Plan {
    QString issue;
    QVector<int> destinations;
    QVector<Match> matches;
};

Plan refuse(QString why)
{
    Plan plan;
    plan.issue = std::move(why);
    return plan;
}

QString tooLarge()
{
    return Document::tr("This scene exceeds the bounds of Remap Selected Palette Uses. Nothing was changed.");
}

bool spend(qsizetype& budget, qsizetype size)
{
    if (size > budget)
        return false;
    budget -= size;
    return true;
}

bool solidSwatch(Swatch const& swatch)
{
    return swatch.id >= 0 && swatch.kind == Swatch::Solid && !swatch.isTexture() && !swatch.cloneOf
        && !swatch.isProtected && swatch.color.isValid() && swatch.color.alpha() > 0;
}

bool artworkDependency(Layer const& layer)
{
    return layer.showsSymbol() || layer.cloneGroup || layer.syncGroup || !layer.morphs.isEmpty()
        || layer.parentBone >= 0 || layer.kind == Layer::Bone || layer.kind == Layer::Quadmap
        || layer.bendOnBones || !layer.bones.isEmpty() || layer.pointDeformer.kind != PointDeformer::None
        || !layer.skin.isEmpty() || !layer.warp.isEmpty() || !layer.quad.isEmpty()
        || !layer.paletteOverrides.isEmpty()
        || std::any_of(layer.effects.cbegin(), layer.effects.cend(), [](Effect const& fx) {
            return fx.enabled && (fx.type == Effect::HoldTiming || fx.type == Effect::Retime || fx.type == Effect::Loop);
        });
}

bool editableLayer(Scene const& scene, QHash<int, int> const& byId, int at, int paletteOwner, bool soloActive)
{
    Layer const& layer = scene.layers[at];
    if (!layer.holdsDrawings() || layer.bitmap || (paletteOwner && layer.id != paletteOwner)
        || !layer.visible || (soloActive && !layer.solo))
        return false;
    bool withinDisplay = scene.display == 0;
    QSet<int> visited;
    for (;;) {
        Layer const& here = scene.layers[at];
        if (visited.contains(here.id) || visited.size() >= 256 || here.locked || artworkDependency(here)
            || (here.kind == Layer::Group && !here.visible))
            return false;
        withinDisplay |= here.id == scene.display;
        visited.insert(here.id);
        if (!here.parent)
            return withinDisplay;
        at = byId.value(here.parent, -1);
        if (at < 0)
            return false;
    }
}

bool finitePoint(QPointF p)
{
    return std::isfinite(p.x()) && std::isfinite(p.y());
}

bool ordinaryPoints(Stroke const& line, qsizetype& geometry)
{
    if (!spend(geometry, line.points.size())) {
        geometry = -1;
        return false;
    }
    return !line.points.isEmpty() && std::all_of(line.points.cbegin(), line.points.cend(), [](StrokePoint const& p) {
        return !p.joint && finitePoint(p.pos) && (!p.handles || (finitePoint(p.in) && finitePoint(p.out)))
            && std::isfinite(p.pressure) && std::isfinite(p.opacity);
    });
}

bool ordinaryFill(Fill const& fill, qsizetype& geometry)
{
    if (fill.follows || !fill.text.isEmpty() || fill.outlines.isEmpty())
        return false;
    for (auto const& outline : fill.outlines) {
        if (!spend(geometry, 1) || !spend(geometry, outline.size())) {
            geometry = -1;
            return false;
        }
        if (outline.size() < 3 || !std::all_of(outline.cbegin(), outline.cend(), finitePoint))
            return false;
    }
    for (auto const& line : fill.contours) {
        if (!spend(geometry, 1)) {
            geometry = -1;
            return false;
        }
        if (line.link || !ordinaryPoints(line, geometry))
            return false;
    }
    return true;
}

template <class Mark> bool directBinding(Mark const& mark, int source)
{
    return mark.swatch == source && !mark.hidden && !mark.locked && !mark.link && !mark.texture && !mark.gradPlaced;
}

struct Bank {
    bool editable = false;
    QHash<quint64, int> identity;
    QHash<int, int> sheets;
};

Plan inspect(Scene const& scene, int source, QVector<Use> const& targets, bool applying)
{
    if (!scene.graph.nodes.isEmpty() || !scene.graph.cables.isEmpty())
        return refuse(Document::tr("Use an ordinary layer-stack scene. Authored node graphs are outside this remap."));
    if (scene.layers.size() > maxLayers || scene.palette.size() > maxSwatches || scene.paletteNames.size() > maxSwatches
        || targets.size() > maxReviewRows)
        return refuse(tooLarge());

    QHash<int, int> swatches;
    for (int i = 0; i < scene.palette.size(); ++i) {
        int const id = scene.palette[i].id;
        if (swatches.contains(id))
            return refuse(Document::tr("Swatch identities are ambiguous. No bindings were changed."));
        swatches.insert(id, i);
    }
    int const entry = swatches.value(source, -1);
    if (entry < 0 || !solidSwatch(scene.palette[entry]))
        return refuse(Document::tr("Choose a nontransparent, unprotected solid local swatch, without a texture or override."));
    int const palette = scene.palette[entry].palette;
    if (palette < 0 || palette >= scene.paletteNames.size() || !scene.paletteLink(palette).isEmpty())
        return refuse(Document::tr("Linked or missing palettes cannot be used for this remap."));
    int const owner = scene.paletteOwner(palette);

    Plan plan;
    for (Swatch const& candidate : scene.palette) {
        if (candidate.id == source || candidate.palette != palette || !solidSwatch(candidate))
            continue;
        if (plan.destinations.size() >= maxChoices || candidate.name.size() > 4096)
            return refuse(tooLarge());
        plan.destinations.append(candidate.id);
    }
    if (plan.destinations.isEmpty())
        return refuse(Document::tr("This palette has no other eligible solid local swatch."));

    QHash<int, int> layers;
    bool solo = false;
    for (int i = 0; i < scene.layers.size(); ++i) {
        Layer const& layer = scene.layers[i];
        if (layer.id <= 0 || layers.contains(layer.id))
            return refuse(Document::tr("Layer identities are ambiguous. No bindings were changed."));
        layers.insert(layer.id, i);
        solo |= layer.solo;
    }

    QHash<int, Bank> banks;
    qsizetype drawings = 32768, objects = 1000000, geometry = 2000000;
    int changed = 0;
    for (Use const& target : targets) {
        if (target.drawing < 0 || target.sheet < 0 || target.sheet >= Drawing::SheetCount || !target.drawingIdentity)
            continue;
        int const at = layers.value(target.layerId, -1);
        if (at < 0)
            continue;
        Layer const& layer = scene.layers[at];
        auto it = banks.find(at);
        if (it == banks.end()) {
            Bank bank;
            bank.editable = editableLayer(scene, layers, at, owner, solo && scene.soloMode);
            if (bank.editable) {
                if (!spend(drawings, layer.drawings.size()))
                    return refuse(tooLarge());
                for (int i = 0; i < layer.drawings.size(); ++i) {
                    quint64 const id = layer.drawings[i].editIdentity;
                    // A repeated runtime ID within the same layer cannot stand for an exact drawing.
                    bank.identity.insert(id, bank.identity.contains(id) ? -1 : i);
                }
            }
            it = banks.insert(at, std::move(bank));
        }
        Bank& bank = it.value();
        if (!bank.editable || bank.identity.value(target.drawingIdentity, -1) != target.drawing
            || !layer.sheetShown(target.sheet) || layer.bitmapSheet(target.sheet))
            continue;
        int& sheets = bank.sheets[target.drawing];
        int const bit = 1 << target.sheet;
        if (sheets & bit)
            return refuse(Document::tr("A drawing/art row was repeated. No bindings were changed."));
        sheets |= bit;

        Drawing const& art = layer.drawings[target.drawing];
        if (!spend(objects, art.pictures.size()))
            return refuse(tooLarge());
        if (!art.model.isEmpty() || !art.rig.isEmpty()
            || std::any_of(art.pictures.cbegin(), art.pictures.cend(), [](Picture const& p) { return p.linked; }))
            continue;
        auto const& strokes = art.strokesOf(target.sheet);
        auto const& fills = art.fillsOf(target.sheet);
        if (!spend(objects, strokes.size()) || !spend(objects, fills.size()))
            return refuse(tooLarge());

        Match match{target, at, {}, {}};
        match.use.strokes = match.use.fills = 0;
        for (int i = 0; i < strokes.size(); ++i) {
            Stroke const& line = strokes[i];
            if (!directBinding(line, source) || !std::isfinite(line.width) || line.width <= 0.0f
                || !ordinaryPoints(line, geometry))
                continue;
            ++match.use.strokes;
            if (applying && match.use.strokes > Document::maxPaletteRemapMarks - changed)
                return refuse(tooLarge());
            if (applying)
                match.strokes.append(i);
        }
        for (int i = 0; i < fills.size(); ++i) {
            Fill const& fill = fills[i];
            if (!directBinding(fill, source) || !ordinaryFill(fill, geometry))
                continue;
            ++match.use.fills;
            if (applying && match.use.strokes + match.use.fills > Document::maxPaletteRemapMarks - changed)
                return refuse(tooLarge());
            if (applying)
                match.fills.append(i);
        }
        if (geometry < 0)
            return refuse(tooLarge());
        int const hits = match.use.strokes + match.use.fills;
        changed += hits;
        if (hits != 0)
            plan.matches.append(std::move(match));
    }
    return plan;
}

} // namespace

QString Document::paletteRemapHistoryBlock() const
{
    if (insideSymbol())
        return tr("Return to the main scene before using Remap Selected Palette Uses.");
    if (!m_editGroups.isEmpty() || !m_editKey.isEmpty())
        return tr("Finish the current edit before remapping palette uses.");
    if (m_undo.canRedo())
        return tr("Redo history is still available. Remap will not discard it.");
    if (m_undo.undoLimit() && m_undo.count() >= m_undo.undoLimit())
        return tr("The undo history is full. Remap will not remove an earlier edit.");
    return {};
}

Review Document::inspectPaletteRemap(int source, QVector<Use> const& targets) const
{
    if (QString why = paletteRemapHistoryBlock(); !why.isEmpty())
        return {std::move(why), {}, {}};
    Plan plan = inspect(m_scene, source, targets, false);
    Review review{std::move(plan.issue), std::move(plan.destinations), {}};
    review.uses.reserve(plan.matches.size());
    for (Match const& entry : std::as_const(plan.matches))
        review.uses.append(entry.use);
    return review;
}

bool Document::remapPaletteUses(int source, int replacement, QVector<Use> const& reviewed)
{
    if (reviewed.size() < minPaletteRemapRows || reviewed.size() > maxPaletteRemapRows
        || !paletteRemapHistoryBlock().isEmpty())
        return false;
    Plan const plan = inspect(m_scene, source, reviewed, true);
    if (!plan.issue.isEmpty() || !plan.destinations.contains(replacement) || plan.matches.size() != reviewed.size())
        return false;
    for (int i = 0; i < reviewed.size(); ++i)
        if (plan.matches[i].use != reviewed[i])
            return false;

    QColor const solid = m_scene.findSwatch(replacement)->color;
    Scene after = m_scene;
    for (Match const& hit : plan.matches) {
        Drawing& art = after.layers[hit.layer].drawings[hit.use.drawing];
        auto bind = [replacement, &solid](auto& marks, QVector<int> const& indices) {
            for (int at : indices) {
                marks[at].swatch = replacement;
                marks[at].color = solid;  // fallback and live binding agree if the swatch later goes missing
            }
        };
        bind(art.strokesOf(hit.use.sheet), hit.strokes);
        bind(art.fillsOf(hit.use.sheet), hit.fills);
    }
    // No timing, relationship or geometry normalization: only these exact binding fields changed.
    pushUndo(new SceneStateCommand(this, m_scene, std::move(after), tr("Remap Selected Palette Uses")));
    return true;
}
