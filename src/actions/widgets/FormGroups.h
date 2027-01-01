// Eclipse - the rows of a long form put in order under headings, by the widget (or layout) each row holds.
#pragma once

#include <QFormLayout>
#include <QLabel>
#include <QList>
#include <QWidget>

namespace FormGroups {

struct Group {
    QString title;
    QList<QObject*> rows;
};

inline bool holds(QLayoutItem* item, QObject const* what)
{
    if (!item || !what)
        return false;
    if (item->widget() == what)
        return true;
    QLayout* const layout = item->layout();
    if (!layout)
        return false;
    if (layout == what)
        return true;
    for (int i = 0; i < layout->count(); ++i)
        if (holds(layout->itemAt(i), what))
            return true;
    return false;
}

inline int rowOf(QFormLayout const& form, QObject const* what)
{
    for (int row = 0; row < form.rowCount(); ++row)
        for (QFormLayout::ItemRole const role : {QFormLayout::FieldRole, QFormLayout::SpanningRole})
            if (holds(form.itemAt(row, role), what))
                return row;
    return -1;
}

inline void moveToEnd(QFormLayout& form, QObject const* what)
{
    int const row = rowOf(form, what);
    if (row < 0)
        return;
    bool const spanning = form.itemAt(row, QFormLayout::SpanningRole) != nullptr;
    QFormLayout::TakeRowResult const taken = form.takeRow(row);
    QWidget* const label = taken.labelItem ? taken.labelItem->widget() : nullptr;
    QWidget* const field = taken.fieldItem ? taken.fieldItem->widget() : nullptr;
    QLayout* const layout = taken.fieldItem ? taken.fieldItem->layout() : nullptr;
    if (layout)
        layout->setParent(nullptr);
    if (spanning && layout)
        form.addRow(layout);
    else if (spanning)
        form.addRow(field);
    else if (layout)
        form.addRow(label, layout);
    else
        form.addRow(label, field);
    delete taken.labelItem;
    if (!layout)
        delete taken.fieldItem;
}

inline QLabel* heading(QFormLayout& form, QString const& title)
{
    auto* const label = new QLabel(title, form.parentWidget());
    label->setObjectName(QStringLiteral("PanelHeading"));
    form.addRow(label);
    return label;
}

inline void collect(QLayoutItem* item, QList<QWidget*>& into)
{
    if (!item)
        return;
    if (QWidget* const w = item->widget()) {
        if (w->focusPolicy() & Qt::TabFocus)
            into << w;
        for (QWidget* const child : w->findChildren<QWidget*>())
            if (child->window() == w->window() && !child->focusProxy() && (child->focusPolicy() & Qt::TabFocus) && !w->focusProxy())
                into << child;
    } else if (QLayout* const layout = item->layout()) {
        for (int i = 0; i < layout->count(); ++i)
            collect(layout->itemAt(i), into);
    }
}

// The rows named go under their headings, in this order; a row not named stays above them. Tab follows the order seen.
inline QList<QLabel*> arrange(QFormLayout& form, QList<Group> const& groups)
{
    QList<QLabel*> headings;
    for (Group const& group : groups) {
        headings << heading(form, group.title);
        for (QObject const* row : group.rows)
            moveToEnd(form, row);
    }
    QList<QWidget*> order;
    for (int row = 0; row < form.rowCount(); ++row)
        for (QFormLayout::ItemRole const role : {QFormLayout::FieldRole, QFormLayout::SpanningRole})
            collect(form.itemAt(row, role), order);
    for (int i = 1; i < order.size(); ++i)
        QWidget::setTabOrder(order[i - 1], order[i]);
    return headings;
}

// A heading shows while a row under it does.
inline void showHeadings(QFormLayout& form, QList<QLabel*> const& headings)
{
    for (QLabel* const label : headings) {
        bool any = false;
        for (int row = rowOf(form, label) + 1; row < form.rowCount() && !any; ++row) {
            QLayoutItem* const spanning = form.itemAt(row, QFormLayout::SpanningRole);
            if (spanning && headings.contains(qobject_cast<QLabel*>(spanning->widget())))
                break;
            any = form.isRowVisible(row);
        }
        form.setRowVisible(label, any);
    }
}

}  // namespace FormGroups
