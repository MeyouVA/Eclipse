// Eclipse - the Objects view's commands: each one step of undo on the current drawing.
#include "canvas/ObjectsPanel.h"
#include "canvas/Canvas.h"
#include "canvas/TextEntry.h"
#include "model/document/Commands.h"

#include <QAbstractItemView>
#include <QTreeWidget>

#include <algorithm>

using DrawingObjects::Ref;

namespace {

// The things of one sheet among these (the sheet of the first); empty when they lie in more than one.
QVector<Ref> oneSheet(QVector<Ref> const& refs)
{
    for (Ref const& ref : refs)
        if (ref.sheet != refs.first().sheet)
            return {};
    return refs;
}

}  // namespace

bool ObjectsPanel::edit(QString const& text, std::function<bool(Drawing&)> const& change)
{
    if (!m_canvas || !m_canvas->canEditCurrentDrawing()) {
        emit message(tr("This drawing cannot be changed here (its layer may be locked)."));
        return false;
    }
    Drawing const* const current = drawing();
    if (!current || !rowsMatchDrawing())
        return false;
    Drawing changed = *current;
    if (!change(changed))
        return false;
    m_canvas->document()->setDrawing(m_canvas->currentLayer(), m_canvas->currentFrame(), changed, text);
    return true;
}

bool ObjectsPanel::editFlags(QString const& text, std::function<bool(Drawing&)> const& change)
{
    bool refused = false;
    bool const edited = edit(text, [&](Drawing& changed) {
        if (!change(changed))
            return false;
        Drawing const* const before = drawing();
        Document const& document = *m_canvas->document();
        int const layer = document.scene().layers[m_canvas->currentLayer()].id;
        auto const protectsOpenText = [&](Canvas const* view) {
            auto const* editor = view ? qobject_cast<TextEntry const*>(view->textEntryEditor()) : nullptr;
            return before && editor && editor->wouldProtectFill(document, layer, *before, changed);
        };
        refused = protectsOpenText(m_canvas) || (m_otherTextView && protectsOpenText(m_otherTextView()));
        return !refused;
    });
    if (refused)
        emit message(tr("Finish or cancel the text before hiding or locking its object. Return finishes editing; Escape cancels it."));
    else
        pushSelection();
    return edited;
}

void ObjectsPanel::flagChanged(QTreeWidgetItem* item, int column)
{
    QVector<Ref> const refs = refsOf(item);
    if (column == NameColumn) {
        if (refs.size() != 1 || item->data(0, RowRole).toInt() != ObjectRow)
            return;
        Ref const ref = refs.first();
        QString const typed = item->text(NameColumn).trimmed();
        bool const renamed = edit(tr("Rename Object"), [&ref, &typed](Drawing& d) {
            QString const own = typed == DrawingObjects::displayName(d, ref) && DrawingObjects::label(d, ref).isEmpty() ? QString() : typed;
            if (own == DrawingObjects::label(d, ref))
                return false;
            DrawingObjects::setLabel(d, ref, own);
            return true;
        });
        if (!renamed)
            scheduleRefresh();
        return;
    }
    bool const on = item->checkState(column) == Qt::Checked;
    if (column == VisibleColumn) {
        if (!editFlags(on ? tr("Show Object") : tr("Hide Object"), [&refs, on](Drawing& d) {
                bool changed = false;
                for (Ref const& ref : refs) {
                    changed = changed || DrawingObjects::hidden(d, ref) == on;
                    DrawingObjects::setHidden(d, ref, !on);
                }
                return changed;
            }))
            scheduleRefresh();
    } else if (column == LockColumn) {
        if (!editFlags(on ? tr("Lock Object") : tr("Unlock Object"), [&refs, on](Drawing& d) {
                bool changed = false;
                for (Ref const& ref : refs) {
                    changed = changed || DrawingObjects::locked(d, ref) != on;
                    DrawingObjects::setLocked(d, ref, on);
                }
                return changed;
            }))
            scheduleRefresh();
    }
}

void ObjectsPanel::setChosenHidden(bool hidden)
{
    QVector<Ref> const refs = chosen();
    editFlags(hidden ? tr("Hide Object") : tr("Show Object"), [&refs, hidden](Drawing& d) {
        bool changed = false;
        for (Ref const& ref : refs) {
            changed = changed || DrawingObjects::hidden(d, ref) != hidden;
            DrawingObjects::setHidden(d, ref, hidden);
        }
        return changed;
    });
}

void ObjectsPanel::setChosenLocked(bool locked)
{
    QVector<Ref> const refs = chosen();
    editFlags(locked ? tr("Lock Object") : tr("Unlock Object"), [&refs, locked](Drawing& d) {
        bool changed = false;
        for (Ref const& ref : refs) {
            changed = changed || DrawingObjects::locked(d, ref) != locked;
            DrawingObjects::setLocked(d, ref, locked);
        }
        return changed;
    });
}

void ObjectsPanel::showOnlyChosen()
{
    showOnly(chosen());
}

void ObjectsPanel::showOnly(QVector<Ref> const& refs)
{
    if (refs.isEmpty())
        return;
    editFlags(refs.size() == 1 ? tr("Show Only Object") : tr("Show Only Objects"), [&refs](Drawing& d) {
        bool changed = false;
        for (int sheet : DrawingObjects::sheetsTopDown())
            for (Ref const& ref : DrawingObjects::stack(d, sheet)) {
                bool const hide = !refs.contains(ref);
                changed = changed || DrawingObjects::hidden(d, ref) != hide;
                DrawingObjects::setHidden(d, ref, hide);
            }
        return changed;
    });
}

void ObjectsPanel::showAll()
{
    edit(tr("Show All Objects"), [](Drawing& d) {
        bool changed = false;
        for (int sheet : DrawingObjects::sheetsTopDown())
            for (Ref const& ref : DrawingObjects::stack(d, sheet)) {
                changed = changed || DrawingObjects::hidden(d, ref);
                DrawingObjects::setHidden(d, ref, false);
            }
        return changed;
    });
}

void ObjectsPanel::renameChosen()
{
    if (!rowsMatchDrawing())
        return;
    QList<QTreeWidgetItem*> const rows = m_list->selectedItems();
    if (rows.size() != 1 || rows.first()->data(0, RowRole).toInt() != ObjectRow || !(rows.first()->flags() & Qt::ItemIsEditable))
        return;
    m_list->editItem(rows.first(), NameColumn);
}

void ObjectsPanel::groupChosen()
{
    QVector<Ref> refs = oneSheet(chosen());
    refs.removeIf([](Ref const& ref) { return ref.kind == Ref::PictureKind; });
    if (refs.size() < 2) {
        emit message(tr("Choose two or more lines or painted areas of one art layer to group them."));
        return;
    }
    edit(tr("Group Objects"), [&refs](Drawing& d) {
        int const sheet = refs.first().sheet;
        int const group = DrawingObjects::freeGroup(d, sheet);
        for (Ref const& ref : refs)
            DrawingObjects::setGroup(d, ref, group);
        // The group gathered where the topmost of it was, in the order its things had.
        QVector<Ref> bottomUp = DrawingObjects::stack(d, sheet);
        QVector<Ref> members;
        int top = -1;
        for (int i = 0; i < bottomUp.size(); ++i)
            if (refs.contains(bottomUp[i])) {
                members.push_back(bottomUp[i]);
                top = i;
            }
        QVector<Ref> order;
        for (int i = 0; i < bottomUp.size(); ++i) {
            if (!refs.contains(bottomUp[i]))
                order.push_back(bottomUp[i]);
            if (i == top)
                order += members;
        }
        DrawingObjects::restack(d, sheet, order);
        return true;
    });
}

void ObjectsPanel::ungroupChosen()
{
    QVector<Ref> const refs = chosen();
    if (!edit(tr("Ungroup Objects"), [&refs](Drawing& d) {
            bool changed = false;
            for (Ref const& ref : refs) {
                changed = changed || DrawingObjects::group(d, ref) != 0;
                DrawingObjects::setGroup(d, ref, 0);
            }
            return changed;
        }))
        emit message(tr("Nothing chosen is in a group."));
}

void ObjectsPanel::moveChosen(int steps)
{
    QVector<Ref> const refs = oneSheet(chosen());
    if (refs.isEmpty() || steps == 0)
        return;
    QString const text = steps >= kToFront ? tr("Bring Object to Front") : steps <= kToBack ? tr("Send Object to Back")
                       : steps > 0 ? tr("Move Object Up") : tr("Move Object Down");
    edit(text, [&refs, steps](Drawing& d) {
        QVector<Ref> order = DrawingObjects::stack(d, refs.first().sheet);
        order.removeIf([&d](Ref const& ref) { return !DrawingObjects::movable(d, ref); });
        auto moving = [&refs](Ref const& ref) { return refs.contains(ref); };
        if (steps >= kToFront || steps <= kToBack) {
            QVector<Ref> picked, rest;
            for (Ref const& ref : std::as_const(order))
                (moving(ref) ? picked : rest).push_back(ref);
            order = steps > 0 ? rest + picked : picked + rest;
        } else if (steps > 0) {
            // Each step: every chosen thing past the one above it, from the top down so they keep their order.
            for (int step = 0; step < steps; ++step)
                for (int i = int(order.size()) - 2; i >= 0; --i)
                    if (moving(order[i]) && !moving(order[i + 1]))
                        std::swap(order[i], order[i + 1]);
        } else {
            for (int step = 0; step < -steps; ++step)
                for (int i = 1; i < order.size(); ++i)
                    if (moving(order[i]) && !moving(order[i - 1]))
                        std::swap(order[i], order[i - 1]);
        }
        return DrawingObjects::restack(d, refs.first().sheet, order);
    });
}

void ObjectsPanel::deleteChosen()
{
    QVector<Ref> const refs = chosen();
    if (refs.isEmpty() || !m_canvas || !m_canvas->canEditCurrentDrawing())
        return;
    m_canvas->clearSelection();
    edit(refs.size() == 1 ? tr("Delete Object") : tr("Delete Objects"), [&refs](Drawing& d) {
        DrawingObjects::remove(d, refs);
        return true;
    });
}

void ObjectsPanel::dropped(QList<QTreeWidgetItem*> const& dragged, QTreeWidgetItem* target, int position)
{
    QVector<Ref> refs;
    for (QTreeWidgetItem const* item : dragged)
        for (Ref const& ref : refsOf(item))
            if (!refs.contains(ref))
                refs.push_back(ref);
    refs = oneSheet(refs);
    Drawing const* const d = drawing();
    if (!d || refs.isEmpty() || !target)
        return;
    int const sheet = refs.first().sheet;
    if (target->data(0, SheetRole).toInt() != sheet) {
        emit message(tr("Objects move only within their own art layer."));
        return;
    }
    int const row = target->data(0, RowRole).toInt();
    // Onto a group: into it, on its top. Onto the sheet: to the top of it, out of any group.
    QVector<Ref> const targetRefs = refsOf(target);
    int joinGroup = 0;
    bool const above = position != 1;
    if (row == GroupRow && position == 2) {
        joinGroup = target->data(0, GroupRole).toInt();
    } else if (row != SheetRow) {
        QTreeWidgetItem const* parent = target->parent();
        joinGroup = parent && parent->data(0, RowRole).toInt() == GroupRow ? parent->data(0, GroupRole).toInt() : 0;
        if (row == GroupRow)
            joinGroup = 0;
    }
    edit(tr("Move Objects"), [&](Drawing& changed) {
        QVector<Ref> bottomUp = DrawingObjects::stack(changed, sheet);
        bottomUp.removeIf([&changed](Ref const& ref) { return !DrawingObjects::movable(changed, ref); });
        QVector<Ref> moving;
        for (Ref const& ref : std::as_const(bottomUp))
            if (refs.contains(ref))
                moving.push_back(ref);
        QVector<Ref> rest = bottomUp;
        rest.removeIf([&moving](Ref const& ref) { return moving.contains(ref); });
        // Where they go among the rest: above the top of what they were dropped on, or below its bottom.
        int at = int(rest.size());
        if (row != SheetRow) {
            QVector<int> places;
            for (Ref const& ref : targetRefs)
                if (int const i = int(rest.indexOf(ref)); i >= 0)
                    places.push_back(i);
            if (!places.isEmpty())
                at = above ? *std::max_element(places.begin(), places.end()) + 1 : *std::min_element(places.begin(), places.end());
        }
        QVector<Ref> order = rest.mid(0, at) + moving + rest.mid(at);
        bool changedGroups = false;
        for (Ref const& ref : std::as_const(refs))
            if (ref.kind != Ref::PictureKind && DrawingObjects::group(changed, ref) != joinGroup) {
                DrawingObjects::setGroup(changed, ref, joinGroup);
                changedGroups = true;
            }
        return DrawingObjects::restack(changed, sheet, order) || changedGroups;
    });
}
