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
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

#include "model/document/Commands.h"
#include "render/effects/Effects.h"
#include "animation/ui/views/NodeLibraryView.h"

namespace {

class NodeFilterEdit final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;
    std::function<void(int)> moveSelection;
    std::function<void()> cancel;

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

// The nodes only a graph wired by hand has, offered by name.
QStringList graphKinds()
{
    return {NodeView::tr("Composite"), NodeView::tr("Group"), NodeView::tr("Display"), NodeView::tr("Note"), NodeView::tr("Waypoint"),
            NodeView::tr("Backdrop")};
}

}  // namespace

QStringList NodeView::insertableNames() const
{
    QStringList names;
    for (NodeLibraryView::Item const& item : NodeLibraryView::items())
        names << item.name;
    for (QString const& kind : graphKinds())
        if (graphMode() || kind == tr("Backdrop"))
            names << kind;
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
        QStringList const kinds = graphKinds();
        GraphNode::Kind const made[] = {GraphNode::Composite, GraphNode::Group, GraphNode::Display, GraphNode::Note, GraphNode::Waypoint};
        for (int k = 0; k < 5; ++k)
            if (wanted.compare(kinds[k], Qt::CaseInsensitive) == 0) {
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
        } else
            report(tr("%1 / %2").arg(found + 1).arg(total),
                   tr("Match %1 of %2: %3.").arg(found + 1).arg(total).arg(matches[found].name), announce);
    };

    struct LastFind { bool submitted = false; bool wired = false; int key = -1; };
    auto const last = std::make_shared<LastFind>();
    auto* const refresh = new QTimer(typed);
    refresh->setSingleShot(true);
    refresh->setInterval(90);
    connect(typed, &QLineEdit::textChanged, typed, [last, refresh, report] {
        *last = {};
        refresh->stop();
        report({}, {}, false);
    });
    connect(m_document, &Document::changed, typed, [last, refresh] {
        if (last->submitted)
            refresh->start();
    });
    connect(refresh, &QTimer::timeout, typed, [this, typed, last, reportMatches] {
        // Refresh counts without selecting or framing a result when the scene changes.
        auto const matches = findMatches(typed->text());
        auto const found = last->wired == graphMode() ? std::find_if(matches.cbegin(), matches.cend(),
                                [last](FindMatch const& match) { return match.key == last->key; }) : matches.cend();
        reportMatches(matches, found == matches.cend() ? -1 : int(found - matches.cbegin()), false);
    });
    connect(typed, &QLineEdit::returnPressed, typed, [this, typed, last, refresh, reportMatches] {
        QString const wanted = typed->text().trimmed();
        if (wanted.isEmpty())
            return;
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
    list->addItems(insertableNames());
    auto* const empty = new QLabel(tr("No matching node types."), &popup);
    empty->setWordWrap(true);
    auto* const actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &popup);
    auto* const add = actions->button(QDialogButtonBox::Ok);
    add->setText(tr("Add Node"));
    add->setAutoDefault(false);
    layout->addWidget(typed);
    layout->addWidget(list, 1);
    layout->addWidget(empty);
    layout->addWidget(actions);
    auto filter = [list, empty, add](QString const& text) {
        int first = -1;
        for (int i = 0; i < list->count(); ++i) {
            bool const shown = list->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive);
            list->item(i)->setHidden(!shown);
            if (shown && first < 0)
                first = i;
        }
        list->setCurrentRow(first);
        empty->setVisible(first < 0);
        add->setEnabled(first >= 0);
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
    emit statusMessage(found ? tr("%n node(s) found.", nullptr, found) : tr("No node found."));
}
