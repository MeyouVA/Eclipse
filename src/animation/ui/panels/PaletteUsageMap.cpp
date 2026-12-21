// Eclipse - a read-only census of exact authored swatch bindings and exposure holds.
#include "animation/ui/panels/PalettePanel.h"

#include "animation/ui/window/ElidedLabel.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMetaObject>
#include <QPersistentModelIndex>
#include <QPixmap>
#include <QPointer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace {

using Text = PalettePanel;
constexpr qsizetype maxLayers = 2048;
constexpr qsizetype maxSwatches = 32768;
constexpr qsizetype maxRows = 2048;
constexpr qsizetype maxHolds = 16384;
constexpr qsizetype maxName = 4096;

struct Hold {
    int first = 0;
    int last = 0;
};

struct Row {
    int layer = 0;
    int drawing = 0;
    int sheet = 0;
    quint64 drawingIdentity = 0;
    QString path;
    QString layerName;
    QString drawingName;
    QStringList flags;
    QVector<Hold> holds;
    int strokes = 0;
    int fills = 0;
    int hidden = 0;
    int locked = 0;
};

struct Report {
    QString problem;
    QString swatch;
    QString palette;
    int swatchId = 0;
    int paletteOrdinal = 0;
    QVector<Row> rows;
    int skippedLayers = 0;
    int skippedDrawings = 0;
    int skippedSheets = 0;
    int skippedTexturedBindings = 0;
};

Report refuse(QString const& text)
{
    Report result;
    result.problem = text;
    return result;
}

QString limits()
{
    return Text::tr("This scene exceeds the limits of the Palette Usage Map. No partial report was shown.");
}

QString artName(int sheet)
{
    switch (sheet) {
    case Drawing::UnderlaySheet: return Text::tr("Underlay Art");
    case Drawing::ColourSheet: return Text::tr("Colour Art");
    case Drawing::LineSheet: return Text::tr("Line Art");
    case Drawing::OverlaySheet: return Text::tr("Overlay Art");
    default: return {};
    }
}

Report scan(Scene const& scene, int swatchId)
{
    if (scene.layers.size() > maxLayers || scene.palette.size() > maxSwatches || scene.paletteNames.size() > maxSwatches)
        return refuse(limits());
    Swatch const* swatch = nullptr;
    for (auto const& entry : scene.palette) {
        if (entry.id != swatchId)
            continue;
        if (swatch)
            return refuse(Text::tr("More than one swatch has this ID. Its bindings cannot be identified safely."));
        swatch = &entry;
    }
    if (!swatch || swatchId == Scene::kNoSwatch || swatch->palette < 0 || swatch->palette >= scene.paletteNames.size())
        return refuse(Text::tr("Choose a current swatch from a local palette."));
    if (!scene.paletteLink(swatch->palette).isEmpty() || swatch->isTexture() || swatch->cloneOf)
        return refuse(Text::tr("Choose a local solid or gradient swatch. Linked palettes, textures and override clones are not mapped."));

    Report result;
    result.swatch = swatch->name;
    result.palette = scene.paletteNames[swatch->palette];
    result.swatchId = swatch->id;
    result.paletteOrdinal = swatch->palette + 1;
    if (result.swatch.size() > maxName || result.palette.size() > maxName)
        return refuse(limits());

    QHash<int, int> layersById;
    bool anySolo = false;
    for (int at = 0; at < scene.layers.size(); ++at) {
        auto const& layer = scene.layers[at];
        if (layer.id <= 0 || layersById.contains(layer.id))
            return refuse(Text::tr("Layer identities in this scene are ambiguous. No usage map was shown."));
        layersById.insert(layer.id, at);
        anySolo |= layer.solo;
    }

    qsizetype drawingBudget = 32768, cellBudget = 2000000, objectBudget = 1000000, holdBudget = maxHolds;
    qsizetype labelBudget = 1024 * 1024;
    auto const take = [](qsizetype& remaining, qsizetype size) {
        if (size < 0 || size > remaining)
            return false;
        remaining -= size;
        return true;
    };
    // Scene storage order, back to front; drawings in their layer's bank, then bottom-to-top art.
    for (auto const& layer : scene.layers) {
        if (layer.kind != Layer::DrawingLayer)
            continue;
        if (layer.showsSymbol() || layer.cloneGroup || layer.syncGroup || !layer.morphs.isEmpty()
            || layer.bendOnBones || layer.pointDeformer.any() || !layer.skin.isEmpty()) {
            ++result.skippedLayers;
            continue;
        }
        if (!take(drawingBudget, layer.drawings.size()))
            return refuse(limits());
        qsizetype const startRow = result.rows.size();
        QSet<int> drawingHits;
        for (int index = 0; index < layer.drawings.size(); ++index) {
            auto const& drawing = layer.drawings[index];
            if (!take(objectBudget, drawing.pictures.size()))
                return refuse(limits());
            if (!drawing.model.isEmpty() || !drawing.rig.isEmpty()
                || std::any_of(drawing.pictures.cbegin(), drawing.pictures.cend(), [](Picture const& p) { return p.linked; })) {
                ++result.skippedDrawings;
                continue;
            }
            for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
                if (layer.bitmapSheet(sheet)) {
                    ++result.skippedSheets;
                    continue;
                }
                auto const& strokes = drawing.strokesOf(sheet);
                auto const& fills = drawing.fillsOf(sheet);
                if (!take(objectBudget, strokes.size()) || !take(objectBudget, fills.size()))
                    return refuse(limits());
                Row row;
                row.layer = layer.id;
                row.drawing = index + 1;
                row.sheet = sheet;
                row.drawingIdentity = drawing.editIdentity;
                auto const count = [&](auto const& marks, int& hits) {
                    for (auto const& mark : marks) {
                        if (mark.swatch != swatchId)
                            continue;
                        if (mark.texture) {
                            ++result.skippedTexturedBindings;
                            continue;
                        }
                        ++hits;
                        row.hidden += int(mark.hidden);
                        row.locked += int(mark.locked);
                    }
                };
                count(strokes, row.strokes);
                count(fills, row.fills);
                if (!row.strokes && !row.fills)
                    continue;
                if (result.rows.size() >= maxRows || drawing.name.size() > maxName || layer.name.size() > maxName)
                    return refuse(limits());
                row.drawingName = drawing.name;
                row.layerName = layer.name;
                if (!layer.sheetShown(sheet))
                    row.flags.append(Text::tr("Art sheet hidden"));
                drawingHits.insert(index);
                result.rows.append(std::move(row));
            }
        }
        if (startRow == result.rows.size())
            continue;

        QStringList parents, flags;
        QSet<int> visited{layer.id};
        bool groupHidden = false, parentLocked = false;
        for (int id = layer.parent; id > 0;) {
            int const at = layersById.value(id, -1);
            if (at < 0 || visited.contains(id) || visited.size() >= 256)
                return refuse(Text::tr("A matched layer has an invalid hierarchy. No usage map was shown."));
            visited.insert(id);
            auto const& parent = scene.layers[at];
            if (parent.name.size() > maxName || !take(labelBudget, parent.name.size() + 32))
                return refuse(limits());
            parents.prepend(Text::tr("%1 [layer %2]").arg(parent.name, QString::number(parent.id)));
            groupHidden |= parent.kind == Layer::Group && !parent.visible;
            parentLocked |= parent.locked;
            id = parent.parent;
        }
        if (!layer.visible) flags.append(Text::tr("Layer disabled"));
        if (groupHidden) flags.append(Text::tr("Disabled parent group"));
        if (anySolo && scene.soloMode && !layer.solo) flags.append(Text::tr("Outside current Solo"));
        if (layer.locked) flags.append(Text::tr("Layer locked"));
        if (parentLocked) flags.append(Text::tr("Ancestor locked"));
        if (!layer.paletteOverrides.isEmpty()) flags.append(Text::tr("Palette overrides configured"));
        parents.append(Text::tr("%1 [layer %2]").arg(layer.name, QString::number(layer.id)));
        QString const path = parents.join(QStringLiteral(" / "));

        // Same boundaries as Layer::isKey, but use a set rather than searching it for every cell.
        int const end = int(std::min<qsizetype>(scene.frameCount(), layer.cells.size()));
        if (!take(cellBudget, end) || !take(cellBudget, layer.keyExposures.size()))
            return refuse(limits());
        QSet<int> const marked(layer.keyExposures.cbegin(), layer.keyExposures.cend());
        QHash<int, QVector<Hold>> holds;
        for (int first = 0; first < end;) {
            int const drawing = layer.cells[first];
            if (drawing < Layer::kNoDrawing || drawing >= layer.drawings.size())
                return refuse(Text::tr("A matched layer has invalid exposure cells. No usage map was shown."));
            int after = first + 1;
            while (after < end && layer.cells[after] == drawing && !marked.contains(after))
                ++after;
            if (drawingHits.contains(drawing)) {
                if (!take(holdBudget, 1))
                    return refuse(limits());
                holds[drawing].append({first + 1, after});
            }
            first = after;
        }
        for (qsizetype at = startRow; at < result.rows.size(); ++at) {
            auto& row = result.rows[at];
            if (!take(labelBudget, path.size() + row.layerName.size() + 2 * row.drawingName.size()))
                return refuse(limits());
            row.path = path;
            row.flags.append(flags);
            row.holds = holds.value(row.drawing - 1);
        }
    }
    return result;
}

QString holdText(Hold const& hold)
{
    return hold.first == hold.last ? QString::number(hold.first) : Text::tr("%1–%2").arg(hold.first).arg(hold.last);
}

QString exposureText(QVector<Hold> const& holds, bool brief)
{
    if (holds.isEmpty())
        return Text::tr("Unexposed");
    if (brief && holds.size() > 2)
        return Text::tr("%1 and %n more", nullptr, int(holds.size() - 1)).arg(holdText(holds.first()));
    QStringList spans;
    spans.reserve(holds.size());
    for (auto const& hold : holds)
        spans.append(holdText(hold));
    return spans.join(QStringLiteral(", "));
}

QString rowName(Row const& row)
{
    return Text::tr("L%1 · D%2  %3 / %4").arg(row.layer).arg(row.drawing).arg(row.layerName, row.drawingName);
}

QString coverage(Report const& result)
{
    return Text::tr("Counts stored stroke and fill bindings, not lookalike colours or rendered appearances. Bitmap pictures, linked assets, symbol or rig content, cloned/synced or morphed art, textured marks, and override substitutions are outside this map. Timing is the authored exposure sheet, not retimed output.")
        + QStringLiteral("\n\n")
        + Text::tr("Skipped in this scene: %1 drawing layers, %2 drawings, %3 bitmap art sheets, and %4 matching textured marks.")
            .arg(result.skippedLayers).arg(result.skippedDrawings).arg(result.skippedSheets).arg(result.skippedTexturedBindings);
}

QString detail(Report const& report, int at)
{
    QString text = Text::tr("Swatch %1: %2\nPalette %3: %4")
        .arg(QString::number(report.swatchId), report.swatch, QString::number(report.paletteOrdinal), report.palette);
    text += QStringLiteral("\n\n");
    if (at >= 0 && at < report.rows.size()) {
        auto const& row = report.rows[at];
        text += Text::tr("%1\nDrawing %2: %3\n%4: %5 strokes, %6 fills. Hidden objects: %7; locked objects: %8.")
            .arg(row.path, QString::number(row.drawing), row.drawingName, artName(row.sheet),
                 QString::number(row.strokes), QString::number(row.fills), QString::number(row.hidden), QString::number(row.locked));
        text += QStringLiteral("\n") + Text::tr("Frames (inclusive): %1").arg(exposureText(row.holds, false));
        if (!row.flags.isEmpty())
            text += QStringLiteral("\n") + row.flags.join(QStringLiteral(" · "));
        text += QStringLiteral("\n\n");
    }
    return text + coverage(report);
}

struct ArtworkPick {
    QPointer<Canvas> view;
    int layer = -1, frame = -1, layerId = 0;
    quint64 drawingId = 0;
    Canvas::Tool tool;
    Canvas::Art art;
    QVector<DrawingObjects::Ref> marks;
};

quint64 drawingIdentity(Scene const& scene, int layer, int frame)
{
    if (layer < 0 || layer >= scene.layers.size())
        return 0;
    Layer const& owner = scene.layers[layer];
    int const index = owner.drawingAt(frame);
    return index >= 0 && index < owner.drawings.size() ? owner.drawings[index].editIdentity : 0;
}

void showRemapDialog(QDialog& map, PalettePanel& panel, Document& document, Report const& report,
                     PalettePanel::RemapBlock const& block)
{
    using Use = Document::PaletteRemapUse;
    QString const role = QStringLiteral("PaletteUsageRemapDialog");
    if (auto* const active = map.findChild<QDialog*>(role, Qt::FindDirectChildrenOnly); active && active->isVisible()) {
        active->raise();
        active->activateWindow();
        return;
    }

    QVector<Use> targets;
    targets.reserve(report.rows.size());
    for (Row const& row : report.rows)
        if (block(row.layer).isEmpty())
            targets.append({row.layer, row.drawing - 1, row.sheet, row.drawingIdentity});
    int const source = report.swatchId;
    auto const review = document.inspectPaletteRemap(source, targets);

    auto* const dialog = new QDialog(&map);
    dialog->setObjectName(role);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(Text::tr("Remap Selected Palette Uses"));
    auto* const column = new QVBoxLayout(dialog);
    auto const plain = [dialog](QString const& text) {
        auto* const label = new QLabel(text, dialog);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        return label;
    };
    auto* const warning = plain(Text::tr("Only checked drawing/art rows change. Every held or repeated exposure of a checked drawing uses its new binding."));
    column->addWidget(warning);
    auto* const origin = new ElidedLabel(dialog);
    origin->setTextFormat(Qt::PlainText);
    origin->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const sourceLabel = Text::tr("From swatch %1: %2 / %3")
        .arg(QString::number(source), report.palette, report.swatch);
    auto const safeTip = [](QString const& literal) {
        return QStringLiteral("<span>%1</span>").arg(literal.toHtmlEscaped());
    };
    origin->setFullText(sourceLabel, safeTip(sourceLabel), Text::tr("Source swatch"), Text::tr("Source swatch"));
    column->addWidget(origin);

    auto* const choice = new QComboBox(dialog);
    choice->setObjectName(QStringLiteral("PaletteUsageRemapDestination"));
    choice->setAccessibleName(Text::tr("Different swatch in the same palette"));
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->setMinimumContentsLength(12);
    choice->addItem(Text::tr("Choose a replacement swatch"), Scene::kNoSwatch);
    QSet<int> const destinationIds(review.destinations.cbegin(), review.destinations.cend());
    for (Swatch const& swatch : document.scene().palette) {
        if (!destinationIds.contains(swatch.id))
            continue;
        QString const label = Text::tr("Swatch %1: %2").arg(QString::number(swatch.id), swatch.name);
        QPixmap tile(18, 14);
        tile.fill(swatch.color);
        choice->addItem(QIcon(tile), label, swatch.id);
        choice->setItemData(choice->count() - 1, safeTip(label + QStringLiteral(" / ") + swatch.color.name(QColor::HexArgb)), Qt::ToolTipRole);
    }
    column->addWidget(choice);

    auto* const table = new QTreeWidget(dialog);
    table->setObjectName(QStringLiteral("PaletteUsageRemapRows"));
    table->setAccessibleName(Text::tr("Check exact drawing and art rows to remap"));
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setHeaderLabels({Text::tr("Drawing"), Text::tr("Art sheet"), Text::tr("Exposure holds"), Text::tr("Marks")});
    table->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table->header()->setStretchLastSection(false);
    column->addWidget(table, 2);
    auto* const details = new QPlainTextEdit(dialog);
    details->setObjectName(QStringLiteral("PaletteUsageRemapDetails"));
    details->setAccessibleName(Text::tr("Exact drawing, frame holds, and eligible mark counts"));
    details->setReadOnly(true);
    details->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    column->addWidget(details, 1);

    int next = 0;  // the model preserves the existing report's target order
    for (Row const& row : report.rows) {
        if (next >= review.uses.size())
            break;
        Use const& use = review.uses[next];
        if (row.layer != use.layerId || row.drawing - 1 != use.drawing || row.sheet != use.sheet
            || row.drawingIdentity != use.drawingIdentity)
            continue;
        auto* const item = new QTreeWidgetItem(table, {rowName(row), artName(row.sheet),
            exposureText(row.holds, true), QString::number(use.strokes + use.fills)});
        item->setData(0, Qt::UserRole, next++);
        item->setCheckState(0, Qt::Unchecked);
        QString const description = Text::tr("%1\nDrawing %2: %3\n%4\nFrames (inclusive): %5\n"
            "Eligible strokes: %6; fills: %7. Other mapped marks on this sheet: %8 (unchanged).")
            .arg(row.path, QString::number(row.drawing), row.drawingName, artName(row.sheet), exposureText(row.holds, false),
                 QString::number(use.strokes), QString::number(use.fills), QString::number(row.strokes + row.fills - use.strokes - use.fills));
        item->setData(0, Qt::UserRole + 1, description);
        item->setData(0, Qt::AccessibleDescriptionRole, description);
        item->setToolTip(0, safeTip(row.path + QStringLiteral(" / ") + row.drawingName));
    }
    QObject::connect(table, &QTreeWidget::currentItemChanged, dialog, [details](QTreeWidgetItem* item) {
        details->setPlainText(item ? item->data(0, Qt::UserRole + 1).toString() : QString());
    });

    auto* const status = plain({});
    status->setObjectName(QStringLiteral("PaletteUsageRemapStatus"));
    column->addWidget(status);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    column->addWidget(buttons);
    auto* const apply = buttons->addButton(Text::tr("Apply Remap"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("PaletteUsageRemapApply"));
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(&map, &QDialog::finished, dialog, &QDialog::reject);
    QObject::connect(dialog, &QDialog::finished, &map, [parent = &map] {
        // After the child closes, restore the existing report instead of stranding its keyboard focus.
        QPointer<QWidget> const expected(QApplication::activeWindow());
        QMetaObject::invokeMethod(parent, [parent, expected] {
            QWidget* const active = QApplication::activeWindow();
            if (!parent->isVisible() || QApplication::activeModalWidget()
                || (active && active != parent && active != expected.data()))
                return;
            parent->raise();
            parent->activateWindow();
            auto* next = parent->findChild<QPushButton*>(QStringLiteral("PaletteUsageRemap"));
            if (!next || !next->isEnabled())
                if (auto* const box = parent->findChild<QDialogButtonBox*>())
                    next = box->button(QDialogButtonBox::Close);
            if (next)
                next->setFocus(Qt::OtherFocusReason);
        }, Qt::QueuedConnection);
    });

    auto const gather = [table, uses = review.uses] {
        QVector<Use> selected;
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            auto const* const item = table->topLevelItem(i);
            if (item->checkState(0) == Qt::Checked)
                selected.append(uses[item->data(0, Qt::UserRole).toInt()]);
        }
        return selected;
    };
    auto const stale = std::make_shared<bool>(false);
    QString const expired = Text::tr("The scene or source swatch changed. Close this dialog and reopen the usage map.");
    QString const unavailable = !review.issue.isEmpty() ? review.issue
        : next < Document::minPaletteRemapRows
            ? Text::tr("Fewer than two eligible rows. Hidden, locked, linked, overridden and unsupported art stays unchanged.") : QString();
    auto const refresh = [=] {
        choice->setToolTip(choice->currentData(Qt::ToolTipRole).toString());
        if (*stale || !unavailable.isEmpty()) {
            status->setText(*stale ? expired : unavailable);
            apply->setEnabled(false);
            return;
        }
        auto const selected = gather();
        int strokes = 0, fills = 0;
        for (auto const& use : selected) {
            strokes += use.strokes;
            fills += use.fills;
        }
        bool const enough = selected.size() >= Document::minPaletteRemapRows && selected.size() <= Document::maxPaletteRemapRows;
        bool const fits = strokes + fills <= Document::maxPaletteRemapMarks;
        QString line = Text::tr("Checked rows: %1. Strokes: %2. Fills: %3.").arg(selected.size()).arg(strokes).arg(fills);
        if (!enough)
            line += Text::tr(" Check %1 to %2 rows.").arg(Document::minPaletteRemapRows).arg(Document::maxPaletteRemapRows);
        else if (!fits)
            line += Text::tr(" Check fewer rows; at most %1 marks can change at once.").arg(Document::maxPaletteRemapMarks);
        else if (choice->currentIndex() < 1)
            line += Text::tr(" Choose a different swatch.");
        status->setText(line);
        apply->setEnabled(enough && fits && choice->currentIndex() >= 1);
    };
    auto const invalidate = [=] {
        *stale = true;
        table->setEnabled(false);
        choice->setEnabled(false);
        refresh();
    };
    QObject::connect(table, &QTreeWidget::itemChanged, dialog, [table, refresh](QTreeWidgetItem* row, int column) {
        if (column == 0)
            table->setCurrentItem(row);
        refresh();
    });
    QObject::connect(choice, &QComboBox::currentIndexChanged, dialog, refresh);
    QObject::connect(&document, &Document::changed, dialog, invalidate);
    QObject::connect(&document, &Document::resetDone, dialog, invalidate);
    QObject::connect(&document, &Document::levelChanged, dialog, invalidate);
    QObject::connect(&panel, &PalettePanel::currentSwatchChanged, dialog, invalidate);
    QPointer<QLabel> const mapSummary(map.findChild<QLabel*>(QStringLiteral("PaletteUsageSummary")));
    QObject::connect(apply, &QPushButton::clicked, dialog, [=, &panel, &document] {
        if (!dialog->isVisible() || !apply->isEnabled() || *stale || panel.currentSwatch() != source)
            return;
        QString why = block(0);
        auto const checked = gather();
        for (auto const& use : checked)
            if (why.isEmpty())
                why = block(use.layerId);
        if (!why.isEmpty()) {
            status->setText(why);
            return;
        }
        // The ordinary document refresh may clear a view's first artwork selection despite unchanged geometry.
        QWidget const* workspace = &panel;
        while (workspace->parentWidget())
            workspace = workspace->parentWidget();
        QVector<ArtworkPick> picks;
        for (Canvas* view : workspace->findChildren<Canvas*>()) {
            if (view->document() != &document || !view->hasSelection())
                continue;
            auto marks = view->selectedObjects();
            if (marks.isEmpty())
                continue;
            int const layer = view->currentLayer(), frame = view->currentFrame();
            quint64 const drawing = drawingIdentity(document.scene(), layer, frame);
            if (!drawing || marks.size() > Document::maxPaletteRemapMarks) {
                status->setText(Text::tr("The current artwork selection cannot be preserved. No bindings were changed."));
                return;
            }
            picks.append({view, layer, frame, document.scene().layers[layer].id, drawing, view->tool(), view->art(), std::move(marks)});
        }

        if (!document.remapPaletteUses(source, choice->currentData().toInt(), checked)) {
            invalidate();  // no partial writes or re-binding an old selection to new art
            return;
        }
        for (ArtworkPick const& pick : std::as_const(picks)) {
            Canvas* const view = pick.view.data();
            auto const& current = document.scene();
            if (view && view->document() == &document && view->currentLayer() == pick.layer && view->currentFrame() == pick.frame
                && view->tool() == pick.tool && view->art() == pick.art && drawingIdentity(current, pick.layer, pick.frame) == pick.drawingId
                && current.layers[pick.layer].id == pick.layerId && view->selectedObjects() != pick.marks)
                view->selectObjects(pick.marks);
        }
        if (mapSummary)
            mapSummary->setText(Text::tr("Remapped %n drawing/art row(s). Reopen the usage map for current results.", nullptr, int(checked.size())));
        dialog->accept();
    });

    refresh();
    if (next > 0) {
        table->setCurrentItem(table->topLevelItem(0));
        table->setFocus();
    } else {
        table->hide();
        details->hide();
        choice->setEnabled(false);
        buttons->button(QDialogButtonBox::Cancel)->setFocus();
    }
    QRect const work = map.screen()->availableGeometry();
    dialog->resize(QSize(650, next > 0 ? 465 : 185).boundedTo(work.size() - QSize(28, 38)));
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

} // namespace

void PalettePanel::addUsageMapAction(QMenu& menu, RemapBlock block)
{
    QPersistentModelIndex const entry(m_list->currentIndex());
    int const swatch = m_current;
    auto* const action = menu.addAction(tr("Palette Usage Map..."));
    action->setObjectName(QStringLiteral("PaletteUsageMap"));
    action->setEnabled(entry.isValid() && swatch != Scene::kNoSwatch && entry.data(Qt::UserRole).toInt() == swatch);
    // Bind the menu to the exact active row. Palette rebuilds invalidate it instead of retargeting a reused ID.
    connect(m_document, &Document::changed, action, [action] { action->setEnabled(false); });
    connect(m_document, &Document::resetDone, action, [action] { action->setEnabled(false); });
    connect(this, &PalettePanel::currentSwatchChanged, action, [action] { action->setEnabled(false); });
    connect(action, &QAction::triggered, this, [this, &menu, entry, swatch, block = std::move(block)] {
        // Hide the exact Options popup before focusing a separate window. Do not wait
        // for the enclosing native exec() to unwind to make this modeless report usable.
        auto* const popup = qobject_cast<QMenu*>(menu.parentWidget());
        if (!popup)
            return;
        popup->hide();
        QMetaObject::invokeMethod(this, [this, entry, swatch, block] {
            if (!QApplication::activePopupWidget() && !QApplication::activeModalWidget()
                && entry.isValid() && entry == m_list->currentIndex() && swatch == m_current)
                showUsageMap(swatch, block);
        }, Qt::QueuedConnection);
    });
}

void PalettePanel::showUsageMap(int swatch, RemapBlock const& block)
{
    QWidget* const host = window();
    QString const role = QStringLiteral("PaletteUsageMapDialog");
    for (auto* previous : findChildren<QDialog*>(role, Qt::FindDirectChildrenOnly))
        if (previous->isVisible())
            previous->close();
    auto* const dialog = new QDialog(this);
    dialog->setObjectName(role);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Palette Usage Map"));

    auto const report = std::make_shared<Report>(m_document->insideSymbol()
        ? refuse(tr("Return to the main scene to map swatch usage. Symbol contents are not mapped."))
        : scan(m_document->scene(), swatch));
    auto* const layout = new QVBoxLayout(dialog);
    auto* const summary = new QLabel(dialog);
    summary->setObjectName(QStringLiteral("PaletteUsageSummary"));
    summary->setWordWrap(true);
    summary->setTextFormat(Qt::PlainText);
    layout->addWidget(summary);

    auto* const table = new QTreeWidget(dialog);
    table->setObjectName(QStringLiteral("PaletteUsageRows"));
    table->setAccessibleName(tr("Authored swatch usage by drawing and art sheet"));
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setHeaderLabels({tr("Layer / Drawing"), tr("Art sheet"), tr("Exposure holds")});
    table->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(table, 2);

    auto* const details = new QPlainTextEdit(dialog);
    details->setObjectName(QStringLiteral("PaletteUsageDetails"));
    details->setAccessibleName(tr("Exact swatch, drawing, exposure and coverage details"));
    details->setReadOnly(true);
    details->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout->addWidget(details, 1);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(buttons);
    auto* const close = buttons->button(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    for (int i = 0; i < report->rows.size(); ++i) {
        auto const& row = report->rows[i];
        auto* const item = new QTreeWidgetItem(table, {rowName(row), artName(row.sheet), exposureText(row.holds, true)});
        item->setData(0, Qt::UserRole, i);
        item->setData(0, Qt::UserRole + 1, row.layer);
        item->setData(0, Qt::UserRole + 2, row.drawing);
        item->setData(0, Qt::UserRole + 3, row.sheet);
    }
    connect(table, &QTreeWidget::currentItemChanged, dialog, [details, report](QTreeWidgetItem* item) {
        if (item)
            details->setPlainText(detail(*report, item->data(0, Qt::UserRole).toInt()));
    });
    if (!report->problem.isEmpty()) {
        summary->setText(report->problem);
        table->hide();
        details->hide();
        close->setFocus();
    } else {
        summary->setText(report->rows.isEmpty()
            ? tr("No direct authored matches in the supported scope. This does not prove that the colour is unused.")
            : tr("%n drawing/art row(s) for the current swatch. Scene frames are numbered from 1.", nullptr, int(report->rows.size())));
        if (report->rows.isEmpty()) {
            details->setPlainText(detail(*report, -1));
            details->setFocus();
        } else {
            table->setCurrentItem(table->topLevelItem(0));
            table->setFocus();
        }
    }

    QPushButton* remap = nullptr;
    if (report->rows.size() >= Document::minPaletteRemapRows) {
        remap = buttons->addButton(tr("Remap Uses..."), QDialogButtonBox::ActionRole);
        remap->setObjectName(QStringLiteral("PaletteUsageRemap"));
        remap->setAutoDefault(false);
        connect(remap, &QPushButton::clicked, dialog, [this, dialog, report, summary, block] {
            if (report->rows.isEmpty() || report->swatchId != currentSwatch())
                return;
            if (QString const why = block(0); !why.isEmpty()) {
                summary->setText(why);
                return;
            }
            showRemapDialog(*dialog, *this, *m_document, *report, block);
        });
    }

    auto const invalidate = [report, table, details, summary, close, remap] {
        if (remap)
            remap->setEnabled(false);
        table->clear();
        table->setEnabled(false);
        details->clear();
        *report = {};
        summary->setText(tr("The scene or swatch changed. Close this map and open it again for current results."));
        close->setFocus();
    };
    connect(m_document, &Document::changed, dialog, invalidate);
    connect(m_document, &Document::resetDone, dialog, invalidate);
    connect(m_document, &Document::levelChanged, dialog, invalidate);
    connect(this, &PalettePanel::currentSwatchChanged, dialog, invalidate);
    QRect const screen = host->screen()->availableGeometry();
    dialog->resize(std::min(685, screen.width() - 36), std::min(505, screen.height() - 46));
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}
