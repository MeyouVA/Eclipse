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

bool ordinaryDrawing(Drawing const& drawing)
{
    return drawing.model.isEmpty() && drawing.rig.isEmpty() && drawing.pictures.size() <= 256
        && std::none_of(drawing.pictures.cbegin(), drawing.pictures.cend(), [](Picture const& picture) {
            return picture.linked || picture.image.isNull();
        });
}

QVector<quint64> drawingBank(Layer const& layer)
{
    QVector<quint64> result;
    result.reserve(layer.drawings.size());
    for (auto const& drawing : layer.drawings)
        result.push_back(drawing.editIdentity);
    return result;
}

QString rowIssue(int at, int id, QString const& issue)
{
    if (at < 0)
        return Document::tr("Layer ID %1: %2").arg(id).arg(issue);
    return Document::tr("Layer %1 (ID %2): %3").arg(at + 1).arg(id).arg(issue);
}

} // namespace

Document::ExposurePattern Document::captureExposurePattern(int layerId, int first, int last) const
{
    return captureExposureRow(layerId, first, last, false);
}

Document::ExposurePattern Document::captureExposureRow(int layerId, int first, int last, bool allowBlank) const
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
            if (!ordinaryDrawing(drawing))
                return deny(tr("Choose ordinary local drawings without linked or missing pictures, rigs or 3D models."));
            inspected.insert(slot);
        }
        pattern.cells.append(drawing.editIdentity);
    }
    if (!allowBlank && inspected.isEmpty())
        return deny(tr("Include at least one drawing in the cells you capture."));
    return pattern;
}

QString Document::planExposurePatternStamp(ExposurePattern const& pattern, int layerId, int first, int last,
                                           QVector<int>* replacement, bool allowBlank) const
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
    ExposurePattern const live = captureExposureRow(pattern.layerId, pattern.first, end, allowBlank);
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

Document::SynchronizedExposurePattern Document::captureSynchronizedExposurePattern(QVector<int> const& layers,
                                                                                   int first, int last) const
{
    auto const deny = [](QString const& issue) { return SynchronizedExposurePattern{{}, {}, issue}; };
    if (layers.size() < 2 || layers.size() > maxSynchronizedExposureLayers || !intervalFits(m_scene, first, last))
        return deny(tr("Select a block of 2 to %1 cells across 2 to %2 ordinary drawing layers.")
            .arg(maxExposurePatternFrames).arg(maxSynchronizedExposureLayers));
    SynchronizedExposurePattern result;
    QSet<int> seen;
    bool anyDrawing = false;
    for (int id : layers) {
        int const at = exactLayer(m_scene, id);
        if (at < 0 || seen.contains(id))
            return deny(tr("Every selected drawing layer must have a distinct, exact identity."));
        seen.insert(id);
        auto row = captureExposureRow(id, first, last, true);
        if (!row.issue.isEmpty())
            return deny(rowIssue(at, id, row.issue));
        auto const& layer = m_scene.layers.at(at);
        if (!std::all_of(layer.drawings.cbegin(), layer.drawings.cend(), ordinaryDrawing))
            return deny(rowIssue(at, id, tr("Use a local drawing bank without linked or missing pictures, rigs or 3D models.")));
        anyDrawing = anyDrawing || std::any_of(row.cells.cbegin(), row.cells.cend(), [](quint64 identity) { return identity != 0; });
        result.rows.push_back(std::move(row));
        result.banks.push_back(drawingBank(layer));
    }
    return anyDrawing ? result : deny(tr("Capture at least one drawing in the selected block."));
}

QString Document::planSynchronizedExposureStamp(SynchronizedExposurePattern const& pattern, QVector<int> const& layers,
                                                 int first, int last, QVector<QVector<int>>* replacement) const
{
    if (!pattern.issue.isEmpty() || pattern.rows.size() < 2 || pattern.rows.size() > maxSynchronizedExposureLayers
        || pattern.rows.size() != pattern.banks.size())
        return tr("Capture a synchronized pattern from this scene first.");
    if (layers.size() != pattern.rows.size())
        return tr("Select the same exact drawing layers that were captured.");
    for (int i = 0; i < layers.size(); ++i)
        if (layers.at(i) != pattern.rows.at(i).layerId)
            return tr("Select the same exact drawing layers that were captured.");

    auto const& head = pattern.rows.front();
    if (!intervalFits(m_scene, first, last) || last - first + 1 != head.cells.size())
        return tr("Select exactly %1 contiguous empty cells on each captured layer.").arg(head.cells.size());
    if (head.first < 0 || head.first >= m_scene.frameCount() || head.cells.size() > m_scene.frameCount() - head.first)
        return tr("The captured cells no longer exist. Select the source and capture it again.");
    if (m_undo.canRedo() || (m_undo.undoLimit() && m_undo.count() >= m_undo.undoLimit()))
        return tr("Applying would discard existing Undo or Redo history. No cells will be changed.");

    int const end = head.first + int(head.cells.size()) - 1;
    auto const live = captureSynchronizedExposurePattern(layers, head.first, end);
    if (!live.issue.isEmpty())
        return live.issue;
    if (live != pattern)
        return tr("The captured source cells or a drawing bank changed. Recapture them before applying.");
    if (first <= end && last >= head.first)
        return tr("Select a separate empty span that does not overlap the captured cells.");

    QVector<QVector<int>> proposed;
    for (auto const& row : pattern.rows) {
        QVector<int> cells;
        if (auto const issue = planExposurePatternStamp(row, row.layerId, first, last, replacement ? &cells : nullptr, true);
            !issue.isEmpty())
            return rowIssue(exactLayer(m_scene, row.layerId), row.layerId, issue);
        if (replacement)
            proposed.push_back(std::move(cells));
    }
    if (replacement)
        *replacement = std::move(proposed);
    return {};
}

QString Document::synchronizedExposureStampIssue(SynchronizedExposurePattern const& pattern, QVector<int> const& layers,
                                                  int first, int last) const
{
    return planSynchronizedExposureStamp(pattern, layers, first, last, nullptr);
}

class ExposurePatternCommand final : public QUndoCommand {
public:
    struct Row {
        int layerId;
        QVector<int> cells;
        QVector<quint64> identities, bank;
    };

    ExposurePatternCommand(Document& doc, int first, QVector<Row> rows)
        : QUndoCommand(rows.size() > 1 ? Document::tr("Stamp Synchronized Exposure Pattern")
                                     : Document::tr("Stamp Exposure Pattern")),
          m_doc(doc), m_first(first), m_rows(std::move(rows)) {}

    bool synchronized() const { return m_rows.size() > 1; }
    void redo() override { replace(true); }
    void undo() override { replace(false); }

private:
    void replace(bool stamp)
    {
        QVector<int> owners;
        for (auto const& row : m_rows) {
            int const at = exactLayer(m_doc.m_scene, row.layerId);
            if (at < 0)
                return;
            auto const& layer = std::as_const(m_doc.m_scene.layers).at(at);
            if (layer.kind != Layer::DrawingLayer || m_first < 0 || m_first >= layer.cells.size()
                || row.cells.size() > layer.cells.size() - m_first || (synchronized() && drawingBank(layer) != row.bank))
                return;
            for (int i = 0; i < row.cells.size(); ++i) {
                int const drawing = row.cells.at(i);
                int const expected = stamp ? Layer::kNoDrawing : drawing;
                if (layer.cells.at(m_first + i) != expected
                    || (drawing != Layer::kNoDrawing && (drawing < 0 || drawing >= layer.drawings.size()
                        || layer.drawings.at(drawing).editIdentity != row.identities.at(i))))
                    return;
            }
            owners.push_back(at);
        }
        // All rows must still be exact before writing to even the first row.
        for (int r = 0; r < m_rows.size(); ++r) {
            auto& layer = m_doc.m_scene.layers[owners.at(r)];
            auto const& cells = m_rows.at(r).cells;
            for (int i = 0; i < cells.size(); ++i)
                layer.cells[m_first + i] = stamp ? cells.at(i) : Layer::kNoDrawing;
        }
        emit m_doc.changed();
    }

    Document& m_doc;
    int m_first;
    QVector<Row> m_rows;
};

bool Document::stampExposurePattern(ExposurePattern const& pattern, int layerId, int first, int last)
{
    QVector<int> replacement;
    if (!planExposurePatternStamp(pattern, layerId, first, last, &replacement).isEmpty())
        return false;
    // Do not run general scene normalization (including sync, compact and key tidy-up).
    QVector<ExposurePatternCommand::Row> rows;
    rows.push_back({layerId, std::move(replacement), pattern.cells, {}});
    pushUndo(new ExposurePatternCommand(*this, first, std::move(rows)));
    return true;
}

bool Document::isExposurePatternHistoryStep(bool redo) const
{
    int const i = m_undo.index() - (redo ? 0 : 1);
    return i >= 0 && i < m_undo.count() && dynamic_cast<ExposurePatternCommand const*>(m_undo.command(i));
}

bool Document::stampSynchronizedExposurePattern(SynchronizedExposurePattern const& pattern, QVector<int> const& layers,
                                                 int first, int last)
{
    QVector<QVector<int>> replacement;
    if (!planSynchronizedExposureStamp(pattern, layers, first, last, &replacement).isEmpty())
        return false;
    QVector<ExposurePatternCommand::Row> rows;
    for (int i = 0; i < pattern.rows.size(); ++i)
        rows.push_back({layers.at(i), std::move(replacement[i]), pattern.rows.at(i).cells, pattern.banks.at(i)});
    pushUndo(new ExposurePatternCommand(*this, first, std::move(rows)));
    return true;
}

bool Document::isSynchronizedExposureHistoryStep(bool redo) const
{
    int const i = m_undo.index() - (redo ? 0 : 1);
    auto const* step = i >= 0 && i < m_undo.count() ? dynamic_cast<ExposurePatternCommand const*>(m_undo.command(i)) : nullptr;
    return step && step->synchronized();
}
