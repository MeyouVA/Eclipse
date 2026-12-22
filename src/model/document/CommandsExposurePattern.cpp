// Eclipse - capture and stamp drawing timing without borrowing clipboard, artwork, or keys.
#include "model/document/Commands.h"

#include <QSet>
#include <algorithm>
#include <utility>

namespace {

int exactLayer(Scene const& scene, int id)
{
    if (id <= 0 || scene.layers.size() > 4096)
        return -1;
    int found = -1;
    for (int i = 0; i < scene.layers.size(); ++i)
        if (scene.layers.at(i).id == id) {
            if (found >= 0)
                return -1;
            found = i;
        }
    return found;
}

QString bankIssue(Scene const& scene, int index)
{
    Layer const& layer = scene.layers.at(index);
    if (!scene.graph.nodes.isEmpty() || !scene.graph.cables.isEmpty())
        return Document::tr("Use Exposure Patterns in an ordinary layer stack without a custom graph.");
    if (layer.kind != Layer::DrawingLayer || layer.showsSymbol() || layer.cloneGroup || layer.syncGroup
        || layer.loopType != Layer::LoopNone || !layer.morphs.isEmpty() || !layer.links.isEmpty()
        || layer.embeddedPivot == Layer::PivotOnParentPeg)
        return Document::tr("Choose an ordinary drawing layer without symbols, linked timing, loops or morphs.");
    QSet<int> parents;
    for (int at = index; at >= 0;) {
        auto const& l = scene.layers.at(at);
        if (!l.visible || l.locked)
            return Document::tr("Show and unlock the drawing layer and its parents first.");
        if (parents.size() >= 256 || parents.contains(l.id))
            return Document::tr("The layer's parent chain is not supported.");
        parents.insert(l.id);
        if (!l.parent)
            break;
        at = exactLayer(scene, l.parent);
        if (at < 0)
            return Document::tr("The layer's parent could not be identified exactly.");
    }
    if (!scene.shows(index))
        return Document::tr("Show the drawing layer before using its pattern.");
    if (layer.cells.size() != scene.frameCount() || layer.drawings.size() > 4096 || layer.keys.size() > 4096
        || layer.keyExposures.size() > 16384)
        return Document::tr("The layer's drawing bank or timing is outside the supported limits.");
    if (std::any_of(layer.keys.cbegin(), layer.keys.cend(), [](Keyframe const& key) { return !key.pose.points.isEmpty(); }))
        return Document::tr("Exposure Patterns does not change timing on layers with animated drawing points.");

    QSet<quint64> identities;
    for (auto const& drawing : layer.drawings) {
        if (!drawing.editIdentity || identities.contains(drawing.editIdentity))
            return Document::tr("The drawings in this layer cannot be identified exactly.");
        identities.insert(drawing.editIdentity);
    }
    return {};
}

bool containsExposureKey(Layer const& layer, int first, int last)
{
    return std::any_of(layer.keyExposures.cbegin(), layer.keyExposures.cend(),
                       [first, last](int key) { return key >= first && key <= last; });
}

bool intervalFits(Scene const& scene, int first, int last)
{
    return first >= 0 && first < last && last < scene.frameCount()
        && last - first < Document::maxExposurePatternFrames;
}

} // namespace

Document::ExposurePattern Document::captureExposurePattern(int layerId, int first, int last) const
{
    auto const deny = [](QString issue) { return ExposurePattern{0, -1, {}, std::move(issue)}; };
    if (insideSymbol() || !m_editGroups.isEmpty() || !m_editKey.isEmpty() || !m_undo.isActive())
        return deny(tr("Finish the current edit and return to the main scene first."));
    int const owner = exactLayer(m_scene, layerId);
    if (owner < 0 || !intervalFits(m_scene, first, last))
        return deny(tr("Select 2 to %1 contiguous cells on one drawing layer.").arg(maxExposurePatternFrames));
    if (QString const issue = bankIssue(m_scene, owner); !issue.isEmpty())
        return deny(issue);

    Layer const& layer = m_scene.layers.at(owner);
    if (containsExposureKey(layer, first, last))
        return deny(tr("Choose source cells without explicit exposure keys. The pattern stores only drawings and blanks."));

    ExposurePattern pattern{layerId, first, {}, {}};
    pattern.cells.reserve(last - first + 1);
    QSet<int> inspected;
    for (int frame = first; frame <= last; ++frame) {
        int const slot = layer.cells.at(frame);
        if (slot == Layer::kNoDrawing) {
            pattern.cells.append(quint64(0));
            continue;
        }
        if (slot < 0 || slot >= layer.drawings.size())
            return deny(tr("A source cell refers to a missing drawing."));
        auto const& drawing = layer.drawings.at(slot);
        if (!inspected.contains(slot)) {
            if (!drawing.model.isEmpty() || !drawing.rig.isEmpty() || drawing.pictures.size() > 256
                || std::any_of(drawing.pictures.cbegin(), drawing.pictures.cend(), [](Picture const& picture) {
                    return picture.linked || picture.image.isNull();
                }))
                return deny(tr("Choose ordinary local drawings without linked or missing pictures, rigs or 3D models."));
            inspected.insert(slot);
        }
        pattern.cells.append(drawing.editIdentity);
    }
    if (inspected.isEmpty())
        return deny(tr("Include at least one drawing in the cells you capture."));
    return pattern;
}

QString Document::planExposurePatternStamp(ExposurePattern const& pattern, int layerId, int first, int last,
                                           QVector<int>* replacement) const
{
    if (pattern.layerId <= 0 || pattern.first < 0 || pattern.cells.size() < 2
        || pattern.cells.size() > maxExposurePatternFrames || pattern.first >= m_scene.frameCount()
        || pattern.cells.size() > m_scene.frameCount() - pattern.first || !pattern.issue.isEmpty())
        return tr("Capture a pattern from the current scene first.");
    if (pattern.layerId != layerId)
        return tr("Select the destination on the exact drawing layer you captured from.");
    if (!intervalFits(m_scene, first, last) || last - first + 1 != pattern.cells.size())
        return tr("Select exactly %1 contiguous empty cells for this pattern.").arg(pattern.cells.size());
    if (m_undo.canRedo() || (m_undo.undoLimit() && m_undo.count() >= m_undo.undoLimit()))
        return tr("Applying would discard existing Undo or Redo history. No cells will be changed.");

    int const end = pattern.first + int(pattern.cells.size()) - 1;
    ExposurePattern const live = captureExposurePattern(pattern.layerId, pattern.first, end);
    if (!live.issue.isEmpty())
        return live.issue;
    if (live != pattern)
        return tr("The captured source cells changed. Recapture them before using this pattern.");
    if (first <= end && last >= pattern.first)
        return tr("Select a separate empty span that does not overlap the captured cells.");

    int const owner = exactLayer(m_scene, layerId);
    Layer const& layer = m_scene.layers.at(owner); // Already checked by the exact live capture above.
    QVector<int> proposed;
    proposed.reserve(pattern.cells.size());
    for (int f = first; f <= last; ++f) {
        if (layer.cells.at(f) != Layer::kNoDrawing)
            return tr("The selected destination includes a drawing. No occupied cell can be replaced.");
        proposed.append(layer.cells.at(pattern.first + (f - first)));
    }
    if (containsExposureKey(layer, first, last))
        return tr("There is an explicit exposure key in the destination. Keep those authored cells untouched.");

    // Cells are explicit; the Timeline also derives hold boundaries from their drawing identities.
    // Keep a new hold from joining either existing neighbor and changing its authored boundary.
    if ((proposed.front() != Layer::kNoDrawing && layer.drawingAt(first - 1) == proposed.front())
        || (proposed.back() != Layer::kNoDrawing && layer.drawingAt(last + 1) == proposed.back()))
        return tr("A new hold would join an existing hold at an edge. Leave a blank cell between them.");
    if (replacement)
        *replacement = std::move(proposed);
    return {};
}

QString Document::exposurePatternStampIssue(ExposurePattern const& pattern, int layerId, int first, int last) const
{
    return planExposurePatternStamp(pattern, layerId, first, last, nullptr);
}

class ExposurePatternCommand final : public QUndoCommand {
public:
    ExposurePatternCommand(Document& doc, int layerId, int first, QVector<int> replacement, QVector<quint64> ids)
        : QUndoCommand(Document::tr("Stamp Exposure Pattern")), m_doc(doc), m_layerId(layerId), m_first(first),
          m_cells(std::move(replacement)), m_identities(std::move(ids)) {}

    void redo() override { replace(true); }
    void undo() override { replace(false); }

private:
    void replace(bool stamp)
    {
        int const at = exactLayer(m_doc.m_scene, m_layerId);
        if (at < 0)
            return;
        Layer& layer = m_doc.m_scene.layers[at];
        if (layer.kind != Layer::DrawingLayer || m_first < 0 || m_first >= layer.cells.size()
            || m_cells.size() > layer.cells.size() - m_first)
            return;
        for (int i = 0; i < m_cells.size(); ++i) {
            int const drawing = m_cells.at(i);
            int const expected = stamp ? Layer::kNoDrawing : drawing;
            if (layer.cells.at(m_first + i) != expected
                || (drawing != Layer::kNoDrawing && (drawing < 0 || drawing >= layer.drawings.size()
                    || layer.drawings.at(drawing).editIdentity != m_identities.at(i))))
                return;
        }
        for (int i = 0; i < m_cells.size(); ++i)
            layer.cells[m_first + i] = stamp ? m_cells.at(i) : Layer::kNoDrawing;
        emit m_doc.changed();
    }

    Document& m_doc;
    int m_layerId, m_first;
    QVector<int> m_cells;
    QVector<quint64> m_identities;
};

bool Document::stampExposurePattern(ExposurePattern const& pattern, int layerId, int first, int last)
{
    QVector<int> replacement;
    if (!planExposurePatternStamp(pattern, layerId, first, last, &replacement).isEmpty())
        return false;
    // Do not run general scene normalization (including sync, compact and key tidy-up).
    pushUndo(new ExposurePatternCommand(*this, layerId, first, std::move(replacement), pattern.cells));
    return true;
}

bool Document::isExposurePatternHistoryStep(bool redo) const
{
    int const i = m_undo.index() - (redo ? 0 : 1);
    return i >= 0 && i < m_undo.count() && dynamic_cast<ExposurePatternCommand const*>(m_undo.command(i));
}
