// Eclipse - the Node View's searches: Find and Insert Node (a list to add from, typed into), and Search For Nodes.
#include "animation/ui/views/NodeView.h"
#include "animation/ui/window/ElidedLabel.h"

#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QHash>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QTextLayout>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

#include "model/document/Commands.h"
#include "render/effects/Effects.h"
#include "animation/ui/views/NodeLibraryView.h"

namespace {

class NodeFilterEdit final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;
    std::function<void(int)> moveSelection;
    std::function<void()> cancel;
    std::function<void(QString const&, QString const&)> showReceipt;
    std::function<void()> syncReceiptScope;

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && handles(static_cast<QKeyEvent*>(event)->key())) {
            event->accept();
            return true;
        }
        return QLineEdit::event(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        int const key = event->key();
        if (!handles(key)) {
            QLineEdit::keyPressEvent(event);
            return;
        }
        event->accept();
        if (key == Qt::Key_Return || key == Qt::Key_Enter)
            emit returnPressed();
        else if (key == Qt::Key_Escape)
            cancel();
        else
            moveSelection(key == Qt::Key_Down ? 1 : -1);
    }

private:
    bool handles(int key) const
    {
        return key == Qt::Key_Return || key == Qt::Key_Enter || (key == Qt::Key_Escape && cancel)
            || ((key == Qt::Key_Up || key == Qt::Key_Down) && moveSelection);
    }
};

struct PickerKind {
    QString name;
    QString about;
};

// Keep the picker names and the meaning of the commands together.
QVector<PickerKind> graphKinds()
{
    return {
        {NodeView::tr("Composite"), NodeView::tr("Combines several image inputs into one.")},
        {NodeView::tr("Group"), NodeView::tr("Keeps related nodes in their own nested graph.")},
        {NodeView::tr("Display"), NodeView::tr("Shows the connected image in Camera. Add it at the top level.")},
        {NodeView::tr("Note"), NodeView::tr("Adds a text note to the graph.")},
        {NodeView::tr("Waypoint"), NodeView::tr("Adds a point for routing cables.")},
        {NodeView::tr("Backdrop"), NodeView::tr("Places a labelled area behind related nodes.")},
    };
}

QString pickerDetailLines(QString const& text, QFont const& font, int width)
{
    width = std::max(1, width);
    QTextLayout wrapped(text, font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    wrapped.setTextOption(option);
    wrapped.beginLayout();
    QTextLine first = wrapped.createLine();
    if (first.isValid())
        first.setLineWidth(width);
    wrapped.endLayout();
    if (!first.isValid() || first.textLength() >= text.size())
        return text;
    auto const split = first.textLength();
    return text.left(split).trimmed() + QLatin1Char('\n')
        + QFontMetrics(font).elidedText(text.mid(split).trimmed(), Qt::ElideRight, width);
}

}  // namespace

QStringList NodeView::insertableNames() const
{
    QStringList names;
    for (NodeLibraryView::Item const& item : NodeLibraryView::items())
        names << item.name;
    for (PickerKind const& kind : graphKinds())
        if (graphMode() || kind.name == tr("Backdrop"))
            names << kind.name;
    names.removeDuplicates();
    return names;
}

bool NodeView::insertByName(QString const& name, QPointF graphPos)
{
    QString const wanted = name.trimmed();
    QPointF const corner = graphPos - QPointF(kNodeWidth / 2.0, kNodeHeight / 2.0);
    if (wanted.compare(tr("Backdrop"), Qt::CaseInsensitive) == 0) {
        addBackdropWithFallback(QString(), graphPos);
        return true;
    }
    if (graphMode()) {
        auto const kinds = graphKinds();
        GraphNode::Kind const made[] = {GraphNode::Composite, GraphNode::Group, GraphNode::Display, GraphNode::Note, GraphNode::Waypoint};
        for (int k = 0; k < 5; ++k)
            if (wanted.compare(kinds[k].name, Qt::CaseInsensitive) == 0) {
                if (made[k] == GraphNode::Waypoint) {
                    addWaypoint(graphPos);
                } else if (made[k] == GraphNode::Display && m_graphGroup) {
                    emit statusMessage(tr("A display goes at the top of the graph, outside the groups."));
                    return false;
                } else {
                    GraphNode n;
                    n.kind = made[k];
                    addGraphNode(n, corner);
                }
                return true;
            }
    }
    for (NodeLibraryView::Item const& item : NodeLibraryView::items()) {
        if (item.name.compare(wanted, Qt::CaseInsensitive) != 0)
            continue;
        if (item.effect && graphMode()) {
            // In a graph wired by hand an effect is a node of its own.
            GraphNode n;
            n.kind = GraphNode::EffectNode;
            n.effect = Effect::made(Effect::Type(item.what.mid(7).toInt()));
            addGraphNode(n, corner);
            return true;
        }
        emit nodeDropped(item.what, corner);
        return true;
    }
    return false;
}

QLineEdit* NodeView::createFindField(QWidget* parent, ElidedLabel* feedback)
{
    auto* const typed = new NodeFilterEdit(parent);
    typed->setObjectName(QStringLiteral("NodeSearch"));
    typed->setPlaceholderText(tr("Find existing nodes…"));
    typed->setAccessibleName(tr("Find existing nodes"));
    QString const help = tr("Type part of a node’s name. Enter brings it into view, then moves to the next match. Escape returns to the graph.");
    typed->setToolTip(help);
    typed->setClearButtonEnabled(true);
    typed->cancel = [this] { setFocus(Qt::ShortcutFocusReason); };

    auto report = [typed, feedback, help](QString const& text, QString const& detail, bool announce) {
        if (feedback->fullText() != text || feedback->accessibleName() != detail) {
            feedback->setFullText(text, detail.isEmpty() ? QString() : QStringLiteral("<qt>%1</qt>").arg(detail.toHtmlEscaped()));
            feedback->setAccessibleName(detail);
            feedback->setVisible(!text.isEmpty());
            typed->setAccessibleDescription(detail.isEmpty() ? QString() : help + QLatin1Char(' ') + detail);
        }
        if (announce && QAccessible::isActive()) {
            QAccessibleAnnouncementEvent event(typed, detail);
            QAccessible::updateAccessibility(&event);
        }
    };
    auto reportMatches = [this, typed, report](QVector<FindMatch> const& matches, int found, bool announce) {
        int const total = int(matches.size());
        if (total == 0)
            report(tr("0 hits"), tr("No matching nodes for “%1”.").arg(typed->text().trimmed()), announce);
        else if (found < 0) {
            QString const count = total == 1 ? tr("1 match") : tr("%1 matches").arg(total);
            QString const shortCount = total == 1 ? tr("1 hit") : tr("%1 hits").arg(total);
            report(shortCount, count, announce);
        } else {
            auto const& match = matches[found];
            QString detail = tr("Match %1 of %2: %3.").arg(found + 1).arg(total).arg(match.name);
            auto const sameName = [&match](FindMatch const& other) {
                return other.key != match.key && other.name.compare(match.name, Qt::CaseInsensitive) == 0;
            };
            auto const duplicate = std::find_if(matches.cbegin(), matches.cend(), sameName);
            if (duplicate != matches.cend()) {
                // Find reports the last match, even after leaving its group or refreshing the scene.
                bool const wired = graphMode();
                auto const groupPath = [this, wired](int key) -> QString {
                    auto const& scene = m_document->scene();
                    QStringList names;
                    if (wired) {
                        auto const* node = scene.graph.node(key);
                        if (!node)
                            return {};
                        int parent = node->group;
                        for (int depth = 0; parent && depth < 256; ++depth) {
                            auto const* group = scene.graph.node(parent);
                            if (!group || group->kind != GraphNode::Group)
                                return {};
                            names << graphNodeName(*group);
                            parent = group->group;
                        }
                        if (parent)
                            return {};
                    } else {
                        int const layer = scene.layerIndex(key);
                        if (layer < 0)
                            return {};
                        int parent = scene.parentIndex(layer);
                        for (int depth = 0; parent >= 0 && depth < 256; ++depth) {
                            if (scene.layers[parent].kind == Layer::Group)
                                names << scene.layers[parent].name;
                            parent = scene.parentIndex(parent);
                        }
                        if (parent >= 0)
                            return {};
                    }
                    names << tr("Top");
                    std::reverse(names.begin(), names.end());
                    return names.join(QStringLiteral(" / "));
                };
                QString const path = groupPath(match.key);
                if (!path.isEmpty())
                    detail += tr(" Path: %1.").arg(path);
                if (path.isEmpty() || std::any_of(duplicate, matches.cend(), [&](FindMatch const& other) {
                        return sameName(other) && groupPath(other.key) == path;
                    }))
                    detail += (wired ? tr(" Node ID: %1.") : tr(" Layer ID: %1.")).arg(match.key);
            }
            report(tr("%1 / %2").arg(found + 1).arg(total), detail, announce);
        }
    };

    struct LastFind { bool submitted = false; bool wired = false; int key = -1; };
    auto const last = std::make_shared<LastFind>();
    auto* const refresh = new QTimer(typed);
    refresh->setSingleShot(true);
    refresh->setInterval(90);
    auto* const receipt = new QTimer(typed);
    receipt->setSingleShot(true);
    receipt->setInterval(6000);
    auto const renderFind = [this, typed, last, reportMatches, report] {
        if (!last->submitted) {
            report({}, {}, false);
            return;
        }
        // Refresh counts without selecting or framing a result when the scene changes.
        auto const matches = findMatches(typed->text());
        auto const found = last->wired == graphMode() ? std::find_if(matches.cbegin(), matches.cend(),
                                [last](FindMatch const& match) { return match.key == last->key; }) : matches.cend();
        reportMatches(matches, found == matches.cend() ? -1 : int(found - matches.cbegin()), false);
    };
    auto const scope = [this] {
        bool const wired = graphMode();
        return std::pair(wired, wired ? m_graphGroup : (enteredGroup() < 0 ? 0 : m_groupId));
    };
    auto const receiptScope = std::make_shared<std::pair<bool, int>>();
    typed->showReceipt = [receipt, receiptScope, scope, report](QString const& text, QString const& detail) {
        *receiptScope = scope();
        receipt->start();
        report(text, detail, true);
    };
    typed->syncReceiptScope = [receipt, receiptScope, scope, renderFind] {
        if (receipt->isActive() && *receiptScope != scope()) {
            receipt->stop();
            renderFind();
        }
    };
    connect(receipt, &QTimer::timeout, typed, renderFind);
    connect(typed, &QLineEdit::textChanged, typed, [last, refresh, receipt, report] {
        *last = {};
        refresh->stop();
        receipt->stop();
        report({}, {}, false);
    });
    connect(m_document, &Document::changed, typed, [last, refresh, receipt, report] {
        if (receipt->isActive()) {
            receipt->stop();
            report({}, {}, false);
        }
        if (last->submitted)
            refresh->start();
    });
    connect(refresh, &QTimer::timeout, typed, [receipt, renderFind] {
        if (!receipt->isActive())
            renderFind();
    });
    connect(typed, &QLineEdit::returnPressed, typed, [this, typed, last, refresh, receipt, reportMatches] {
        QString const wanted = typed->text().trimmed();
        if (wanted.isEmpty())
            return;
        receipt->stop();
        auto const matches = findMatches(wanted);
        bool const wired = graphMode();
        int const found = revealNextMatch(matches);
        *last = {true, wired, found < 0 ? -1 : matches[found].key};
        refresh->stop();
        reportMatches(matches, found, true);
        if (found < 0)
            emit statusMessage(tr("No node matches “%1”.").arg(wanted));
        else
            emit statusMessage(tr("Found %1. Press Enter for the next match.").arg(matches[found].name));
    });
    return typed;
}

void NodeView::syncFindReceiptScope()
{
    auto* const field = static_cast<NodeFilterEdit*>(m_search);
    if (field && field->syncReceiptScope)
        field->syncReceiptScope();
}

void NodeView::onActionFindAndInsert()
{
    // Sample the live cursor here; passive moves need not update the graph's gesture state.
    QPoint const global = QCursor::pos();
    QPoint const local = mapFromGlobal(global);
    int const graphHeight = std::max(0, height() - m_navigation->height());
    QPointF at(width() / 2.0, graphHeight / 2.0);
    if (QRect(0, 0, width(), graphHeight).contains(local) && QApplication::widgetAt(global) == this) {
        QRectF const path = graphMode() ? graphPathRect() : pathRect();
        if (!path.contains(local) && !visibleNavigatorRect().contains(local))
            at = local;
    }
    showAddPicker(at);
}

void NodeView::showAddPicker(QPointF at)
{
    QDialog popup(this, Qt::Popup | Qt::FramelessWindowHint);
    popup.setObjectName(QStringLiteral("NodeFindInsert"));
    popup.setWindowTitle(tr("Add Node"));
    popup.setAccessibleName(tr("Add node"));
    auto* const layout = new QVBoxLayout(&popup);
    layout->setContentsMargins(8, 8, 8, 8);
    auto* const typed = new NodeFilterEdit(&popup);
    typed->setObjectName(QStringLiteral("NodeFindInsertText"));
    typed->setPlaceholderText(tr("Search node types…"));
    typed->setAccessibleName(tr("Search node types to add"));
    typed->setClearButtonEnabled(true);
    auto* const list = new QListWidget(&popup);
    list->setObjectName(QStringLiteral("NodeFindInsertList"));
    list->setAccessibleName(tr("Node types"));
    QHash<QString, QString> descriptions;
    for (NodeLibraryView::Item const& item : NodeLibraryView::items())
        if (!descriptions.contains(item.name))
            descriptions.insert(item.name, item.about);
    for (PickerKind const& kind : graphKinds())
        if (graphMode() || kind.name == tr("Backdrop"))
            descriptions.insert(kind.name, kind.about);
    for (QString const& name : insertableNames()) {
        auto* const row = new QListWidgetItem(name, list);
        QString const about = descriptions.value(name);
        row->setData(Qt::AccessibleDescriptionRole, about);
        if (!about.isEmpty())
            row->setToolTip(QStringLiteral("<qt>%1</qt>").arg(about.toHtmlEscaped()));
    }
    auto* const detail = new QLabel(&popup);
    detail->setObjectName(QStringLiteral("NodePickerDescription"));
    detail->setTextFormat(Qt::PlainText);
    detail->setMargin(3);
    detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    detail->setFixedHeight(2 * detail->fontMetrics().lineSpacing() + 6);
    QString const keyHelp = tr("Use Up and Down to choose a node. Enter adds it. Escape cancels.");
    typed->setToolTip(keyHelp);
    auto* const actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &popup);
    auto* const add = actions->button(QDialogButtonBox::Ok);
    add->setText(tr("Add Node"));
    add->setAutoDefault(false);
    layout->addWidget(typed);
    layout->addWidget(list, 1);
    layout->addWidget(detail);
    layout->addWidget(actions);
    auto describe = [this, typed, list, detail, keyHelp](bool announce) {
        auto* const row = list->currentItem();
        QString const about = row && !row->isHidden() ? row->data(Qt::AccessibleDescriptionRole).toString() : QString();
        QString const text = row && !row->isHidden() ? (about.isEmpty() ? row->text() : tr("%1: %2").arg(row->text(), about))
                                                     : tr("No matching node types.");
        detail->setText(pickerDetailLines(text, detail->font(), detail->contentsRect().width() - 2 * detail->margin()));
        if (detail->accessibleName() == text)
            return;
        detail->setAccessibleName(text);
        detail->setToolTip(QStringLiteral("<qt>%1</qt>").arg(text.toHtmlEscaped()));
        typed->setAccessibleDescription(text + QLatin1Char(' ') + keyHelp);
        if (announce && typed->hasFocus() && QAccessible::isActive()) {
            QAccessibleAnnouncementEvent event(typed, text);
            QAccessible::updateAccessibility(&event);
        }
    };
    connect(list, &QListWidget::currentItemChanged, &popup, [describe] { describe(true); });
    auto filter = [list, add, describe](QString const& text) {
        int first = -1;
        for (int i = 0; i < list->count(); ++i) {
            bool const shown = list->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive);
            list->item(i)->setHidden(!shown);
            if (shown && first < 0)
                first = i;
        }
        list->setCurrentRow(first);
        add->setEnabled(first >= 0);
        describe(true);
    };
    filter(QString());
    connect(typed, &QLineEdit::textChanged, &popup, filter);
    typed->moveSelection = [list](int step) {
        int const count = list->count();
        if (count == 0)
            return;
        int row = list->currentRow();
        for (int tried = 0; tried < count; ++tried) {
            row = (row + step + count) % count;
            if (!list->item(row)->isHidden()) {
                list->setCurrentRow(row);
                return;
            }
        }
    };
    typed->cancel = [&popup] { popup.reject(); };
    QString chosen;
    auto choose = [&] {
        if (QListWidgetItem* const item = list->currentItem(); item && !item->isHidden()) {
            chosen = item->text();
            popup.accept();
        }
    };
    connect(typed, &QLineEdit::returnPressed, &popup, choose);
    connect(list, &QListWidget::itemActivated, &popup, choose);
    connect(actions, &QDialogButtonBox::accepted, &popup, choose);
    connect(actions, &QDialogButtonBox::rejected, &popup, &QDialog::reject);
    QPoint pos = mapToGlobal(at.toPoint());
    QScreen* target = QGuiApplication::screenAt(pos);
    if (!target)
        target = screen();
    if (target)
        popup.setScreen(target);
    popup.ensurePolished();
    QSize size = QSize(270, 310).expandedTo(popup.minimumSizeHint());
    if (QRect const bounds = target ? target->availableGeometry() : QRect(); !bounds.isEmpty()) {
        size = size.boundedTo(bounds.size());
        pos.setX(std::clamp(pos.x(), bounds.left(), bounds.right() - size.width() + 1));
        pos.setY(std::clamp(pos.y(), bounds.top(), bounds.bottom() - size.height() + 1));
    }
    popup.setFixedSize(size);
    popup.setGeometry(QRect(pos, size));
    layout->activate();
    describe(false);
    typed->setFocus(Qt::PopupFocusReason);
    popup.exec();
    if (!chosen.isEmpty())
        insertByName(chosen, toGraph(at));
}

QString NodeView::nodeTypeName(int key) const
{
    Scene const& scene = m_document->scene();
    auto layerKind = [&](int l) {
        if (l < 0 || l >= scene.layers.size())
            return QString();
        static char const* const kinds[] = {QT_TR_NOOP("Drawing"), QT_TR_NOOP("Peg"), QT_TR_NOOP("Camera"), QT_TR_NOOP("Sound"), QT_TR_NOOP("Colour-Card"),
                                            QT_TR_NOOP("Group"), QT_TR_NOOP("Bone"), QT_TR_NOOP("Quadmap"), QT_TR_NOOP("Annotation")};
        int const kind = scene.layers[l].kind;
        return kind >= 0 && kind < 9 ? tr(kinds[kind]) : QString();
    };
    if (!graphMode())
        return layerKind(scene.layerIndex(key));
    GraphNode const* const n = scene.graph.node(key);
    if (!n)
        return QString();
    switch (n->kind) {
    case GraphNode::LayerNode: return layerKind(scene.layerIndex(n->layer));
    case GraphNode::Composite: return tr("Composite");
    case GraphNode::EffectNode: return Effects::name(Effect::made(n->effect.type), scene).section(QStringLiteral("  "), 0, 0);
    case GraphNode::Group: return tr("Group");
    case GraphNode::GroupIn: return tr("Multi-Port-In");
    case GraphNode::GroupOut: return tr("Multi-Port-Out");
    case GraphNode::Display: return tr("Display");
    case GraphNode::Note: return tr("Note");
    case GraphNode::Waypoint: return tr("Waypoint");
    default: return QString();
    }
}

QStringList NodeView::nodeTypeNames() const
{
    // The kinds the scene has nodes of.
    QStringList names;
    Scene const& scene = m_document->scene();
    if (graphMode())
        for (GraphNode const& n : scene.graph.nodes)
            names << nodeTypeName(n.id);
    else
        for (Layer const& l : scene.layers)
            names << nodeTypeName(l.id);
    names.removeAll(QString());
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

int NodeView::selectMatching(QString const& text, bool caseSensitive, QStringList const& types)
{
    Scene const& scene = m_document->scene();
    Qt::CaseSensitivity const how = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    auto fits = [&](QString const& name, int key) {
        return (text.trimmed().isEmpty() || name.contains(text.trimmed(), how)) && (types.isEmpty() || types.contains(nodeTypeName(key)));
    };
    // Found anywhere; the view goes to the level of the first, where those found are picked.
    if (graphMode()) {
        QVector<int> found;
        for (GraphNode const& n : scene.graph.nodes)
            if (n.kind != GraphNode::GroupIn && n.kind != GraphNode::GroupOut && fits(graphNodeName(n), n.id))
                found << n.id;
        if (found.isEmpty())
            return 0;
        int const level = scene.graph.node(found.first())->group;
        if (level != m_graphGroup)
            enterGraphGroup(level);
        m_graphPicked.clear();
        for (int id : std::as_const(found))
            if (scene.graph.node(id)->group == level)
                m_graphPicked << id;
        m_graphNode = m_graphPicked.last();
        emitPicked();
        onActionCentreOnSelection();
        update();
        return int(found.size());
    }
    QVector<int> found;
    for (int l = int(scene.layers.size()) - 1; l >= 0; --l)
        if (fits(scene.layers[l].name, scene.layers[l].id))
            found << l;
    if (found.isEmpty())
        return 0;
    selectLayers(found);
    onActionCentreOnSelection();
    return int(found.size());
}

void NodeView::onActionSearchNodes()
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("NodeSearchDialog"));
    dialog.setWindowTitle(tr("Search For Nodes"));
    QVBoxLayout* const layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Find :"), &dialog));
    QLineEdit* const text = new QLineEdit(&dialog);
    text->setObjectName(QStringLiteral("NodeSearchFind"));
    layout->addWidget(text);
    QCheckBox* const caseSensitive = new QCheckBox(tr("Case Sensitive"), &dialog);
    caseSensitive->setObjectName(QStringLiteral("NodeSearchCase"));
    layout->addWidget(caseSensitive);
    QCheckBox* const byType = new QCheckBox(tr("Search by Node Type"), &dialog);
    byType->setObjectName(QStringLiteral("NodeSearchByType"));
    layout->addWidget(byType);
    QLabel* const typesLabel = new QLabel(tr("Available Node Types :"), &dialog);
    layout->addWidget(typesLabel);
    QListWidget* const types = new QListWidget(&dialog);
    types->setObjectName(QStringLiteral("NodeSearchTypes"));
    types->setSelectionMode(QAbstractItemView::MultiSelection);
    types->addItems(nodeTypeNames());
    types->setEnabled(false);
    layout->addWidget(types);
    connect(byType, &QCheckBox::toggled, types, &QWidget::setEnabled);
    QDialogButtonBox* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QStringList wanted;
    if (byType->isChecked())
        for (QListWidgetItem* item : types->selectedItems())
            wanted << item->text();
    int const found = selectMatching(text->text(), caseSensitive->isChecked(), wanted);
    int const selected = found ? int(graphMode() ? m_graphPicked.size() : pickedLayers().size()) : 0;
    QString const detail = found ? tr("Nodes found: %1. Selected in one level: %2.").arg(found).arg(selected)
                                 : tr("No matching nodes. Selection unchanged.");
    QString const compact = !found ? tr("0 hits") : selected == found ? tr("%1 selected").arg(selected)
                                                                      : tr("%1 sel. / %2").arg(selected).arg(found);
    auto* const field = static_cast<NodeFilterEdit*>(m_search);
    if (field && field->isVisible() && !field->visibleRegion().isEmpty() && field->showReceipt)
        field->showReceipt(compact, detail);
    else
        emit statusMessage(detail);
}
