// Eclipse - the Node Library view: the kinds of layer and effect there are, to add from.
#include "animation/ui/views/NodeLibraryView.h"
#include "model/scene/EffectKinds.h"
#include "animation/ui/window/ElidedLabel.h"

#include <QDir>
#include <QFileInfo>
#include <QShowEvent>

#include <QAccessible>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "model/document/Commands.h"
#include "model/scene/Scene.h"

namespace {

struct Entry {
    char const* name;
    char const* what;
    char const* about;
    char const* category;
};

static Entry const kLayers[] = {
    {QT_TR_NOOP("Drawing"), "InsertDrawing", QT_TR_NOOP("A layer of drawings"), QT_TR_NOOP("Image")},
    {QT_TR_NOOP("Peg"), "InsertPeg", QT_TR_NOOP("Moves the layers attached to it"), QT_TR_NOOP("Move")},
    {QT_TR_NOOP("Camera"), "InsertCamera", QT_TR_NOOP("What the scene is seen through"), QT_TR_NOOP("Move")},
    {QT_TR_NOOP("Colour-Card"), "InsertColourCard", QT_TR_NOOP("Fills the frame with one colour"), QT_TR_NOOP("Image")},
    {QT_TR_NOOP("Group"), "InsertGroup", QT_TR_NOOP("Holds other layers"), QT_TR_NOOP("Group")},
    {QT_TR_NOOP("Bone"), "InsertBone", QT_TR_NOOP("A peg with a length; what hangs on it turns with it"), QT_TR_NOOP("Move")},
    {QT_TR_NOOP("Quadmap"), "InsertQuadmap", QT_TR_NOOP("Pulls what is attached to it by four corners"), QT_TR_NOOP("Deformation")},
    {QT_TR_NOOP("Sound"), "ImportSound", QT_TR_NOOP("A sound file, played from a frame on"), QT_TR_NOOP("Sound")},
    {QT_TR_NOOP("Parent Peg"), "InsertParentPeg", QT_TR_NOOP("A peg put over the current layer, which then hangs from it"), QT_TR_NOOP("Move")},
    {QT_TR_NOOP("Clone"), "CloneLayer", QT_TR_NOOP("Shows the current layer's drawings, with timing of its own"), QT_TR_NOOP("Image")},
    {QT_TR_NOOP("Clone with Timing"), "CloneLayerTiming", QT_TR_NOOP("Shows the current layer's drawings with its timing too"), QT_TR_NOOP("Image")},
    {QT_TR_NOOP("Synced Drawing"), "AddSyncedLayer", QT_TR_NOOP("A drawing layer of its own that keeps the current layer's timing"), QT_TR_NOOP("Image")},
    {QT_TR_NOOP("Symbol"), "CreateEmptySymbol", QT_TR_NOOP("A symbol: layers kept together, shown by one layer"), QT_TR_NOOP("Group")},
    {QT_TR_NOOP("Envelope Deformer"), "CreateEnvelope", QT_TR_NOOP("An outline round what is selected that pulls the artwork about"), QT_TR_NOOP("Deformation")},
    {QT_TR_NOOP("Write"), "WriteOutputs", QT_TR_NOOP("A render kept with the scene: images or a movie, made with Render Write Nodes"), QT_TR_NOOP("Output")},
};

bool plainListNavigation(Qt::KeyboardModifiers modifiers)
{
    return modifiers == Qt::NoModifier || modifiers == Qt::KeypadModifier;
}

class LibraryList : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && hasFocus()) {
            auto const* const key = static_cast<QKeyEvent const*>(event);
            // Keep native Home and End ahead of the project's First and Last Frame.
            if (plainListNavigation(key->modifiers()) && (key->key() == Qt::Key_Home || key->key() == Qt::Key_End)) {
                event->accept();
                return true;
            }
        }
        return QListWidget::event(event);
    }
};

}  // namespace

QVector<NodeLibraryView::Item> NodeLibraryView::items()
{
    QVector<Item> out;
    for (Entry const& e : kLayers)
        out.push_back({tr(e.name), QString::fromLatin1(e.what), tr(e.about), tr(e.category), false});
    for (EffectKind const& kind : EffectKind::all())
        if (kind.category)
            out.push_back({kind.shownName(), QStringLiteral("effect:%1").arg(int(kind.type)), kind.shownAbout(), kind.shownCategory(), true});
    return out;
}

NodeLibraryView::NodeLibraryView(QWidget* parent) : QWidget(parent)
{
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("NodeLibrarySearch"));
    m_search->setPlaceholderText(tr("Search"));
    m_search->setClearButtonEnabled(true);
    // (A list whose items, dragged out, say what they are - to drop in the Node View.)
    class Dragged : public LibraryList {
    public:
        using LibraryList::LibraryList;

    protected:
        QModelIndex moveCursor(CursorAction action, Qt::KeyboardModifiers modifiers) override
        {
            if (hasFocus() && plainListNavigation(modifiers) && (action == MoveHome || action == MoveEnd)) {
                // Qt can choose a hidden end row; keep its selection behavior but give it an available result.
                bool const first = action == MoveHome;
                int const step = first ? 1 : -1;
                for (int row = first ? 0 : count() - 1; row >= 0 && row < count(); row += step) {
                    auto const* const result = item(row);
                    if (!result->isHidden() && result->flags().testFlag(Qt::ItemIsEnabled)
                        && result->flags().testFlag(Qt::ItemIsSelectable) && !result->data(Qt::UserRole).toString().isEmpty())
                        return indexFromItem(result);
                }
                return {};
            }
            return LibraryList::moveCursor(action, modifiers);
        }

        QMimeData* mimeData(QList<QListWidgetItem*> const& items) const override
        {
            QString const what = items.isEmpty() ? QString() : items.first()->data(Qt::UserRole).toString();
            if (what.isEmpty())
                return nullptr;
            QMimeData* const data = new QMimeData;
            data->setData(QLatin1String(NodeLibraryView::mimeType()), what.toUtf8());
            return data;
        }
    };
    m_list = new Dragged(this);
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setObjectName(QStringLiteral("NodeLibraryList"));
    auto heading = [this](QString const& text) {
        QListWidgetItem* const item = new QListWidgetItem(text, m_list);
        item->setFlags(Qt::NoItemFlags);
        QFont bold = item->font();
        bold.setBold(true);
        item->setFont(bold);
        item->setForeground(QColor(170, 170, 170));
    };
    auto entry = [this](Item const& e) {
        QListWidgetItem* const item = new QListWidgetItem(QStringLiteral("    ") + e.name, m_list);
        item->setData(Qt::UserRole, e.what);
        item->setToolTip(e.about);
        item->setData(Qt::AccessibleDescriptionRole,
                      (e.effect ? tr("Effect category: %1. %2") : tr("Category: %1. %2")).arg(e.category, e.about));
        item->setData(Qt::UserRole + 1, e.category);
    };
    heading(tr("Layers"));
    for (Item const& e : items())
        if (!e.effect)
            entry(e);
    heading(tr("Effects (added to the current layer)"));
    for (Item const& e : items())
        if (e.effect)
            entry(e);
    m_addButton = new QPushButton(tr("Add"), this);
    m_addButton->setObjectName(QStringLiteral("NodeLibraryAdd"));
    m_emptyState = new ElidedLabel(this);
    m_emptyState->setObjectName(QStringLiteral("NodeLibraryEmptyState"));
    m_emptyState->setTextFormat(Qt::PlainText);
    m_emptyState->setWidthMode(ElidedLabel::WidthMode::Readout);
    m_emptyState->setAlignment(Qt::AlignLeading | Qt::AlignVCenter);
    QSizePolicy emptyPolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    emptyPolicy.setRetainSizeWhenHidden(true);
    m_emptyState->setSizePolicy(emptyPolicy);
    m_emptyState->hide();
    QVBoxLayout* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    // The kinds there are, down the left: one chosen shows only what is of that kind.
    m_categories = new LibraryList(this);
    m_categories->setObjectName(QStringLiteral("NodeLibraryCategories"));
    loadCategories();
    fillCategories(QString());
    m_categories->setFixedWidth(104);
    QHBoxLayout* const lists = new QHBoxLayout;
    lists->setSpacing(4);
    lists->addWidget(m_categories);
    lists->addWidget(m_list, 1);
    layout->addWidget(m_search);
    layout->addLayout(lists, 1);
    auto* const footer = new QHBoxLayout;
    footer->addWidget(m_emptyState, 1);
    footer->addWidget(m_addButton, 0, Qt::AlignRight);
    layout->addLayout(footer);
    connect(m_search, &QLineEdit::textChanged, this, &NodeLibraryView::filter);
    connect(m_categories, &QListWidget::currentRowChanged, this, [this] { filter(m_search->text()); });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) { add(item->data(Qt::UserRole).toString()); });
    connect(m_list, &QListWidget::currentItemChanged, this, &NodeLibraryView::updateAddButton);
    connect(m_list, &QListWidget::itemSelectionChanged, this, &NodeLibraryView::updateAddButton);
    connect(m_addButton, &QPushButton::clicked, this, [this] { add(selectedWhatForAdd()); });
}

QString NodeLibraryView::selectedWhatForAdd() const
{
    auto const* const item = m_list->currentItem();
    return item && item->isSelected() && !item->isHidden() ? item->data(Qt::UserRole).toString() : QString();
}

void NodeLibraryView::updateAddButton()
{
    bool const canAdd = !selectedWhatForAdd().isEmpty();
    m_addButton->setEnabled(canAdd);
    m_addButton->setToolTip(canAdd ? tr("Adds what is chosen to the scene. A double click does the same.")
                                  : tr("Select a result to add it to the scene."));
}

void NodeLibraryView::filter(QString const& text)
{
    // The headings stay; of the rest, those whose name or description has the words (and are of the category chosen).
    QString const category = currentCategory();
    QString const query = text.trimmed();
    bool const own = m_user.contains(category);
    bool categoryHasEntries = false;
    bool hasMatches = false;
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem* const item = m_list->item(i);
        if (item->data(Qt::UserRole).toString().isEmpty())
            continue;
        bool const worded = query.isEmpty() || item->text().contains(query, Qt::CaseInsensitive)
                            || item->toolTip().contains(query, Qt::CaseInsensitive);
        bool const kind = m_categories->currentRow() <= 0
                          || (own ? m_user.value(category).contains(item->data(Qt::UserRole).toString()) : item->data(Qt::UserRole + 1).toString() == category);
        bool const matches = worded && kind;
        categoryHasEntries |= kind;
        hasMatches |= matches;
        item->setHidden(!matches);
    }
    QString const caption = hasMatches ? QString() : categoryHasEntries ? tr("No matches") : tr("Empty category");
    QString const help = hasMatches ? QString()
        : categoryHasEntries ? tr("No entries match in this category. Clear Search to show its entries.")
                             : tr("This category has no entries. Choose another category or All.");
    if (m_emptyState->fullText() != caption || m_emptyState->accessibleDescription() != help) {
        m_emptyState->setFullText(caption, help);
        m_emptyState->setAccessibleDescription(help);
        m_emptyState->setVisible(!caption.isEmpty());
        m_search->setAccessibleDescription(help);
        if (!help.isEmpty() && m_search->hasFocus() && QAccessible::isActive()) {
            QAccessibleAnnouncementEvent announcement(m_search, help);
            QAccessible::updateAccessibility(&announcement);
        }
    }
    updateAddButton();
}

void NodeLibraryView::loadCategories()
{
    QSettings const s(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
    m_user.clear();
    QJsonObject const stored = QJsonDocument::fromJson(s.value(QStringLiteral("nodeLibrary/categories")).toByteArray()).object();
    for (auto it = stored.begin(); it != stored.end(); ++it) {
        QStringList whats;
        for (QJsonValue const& v : it.value().toArray())
            whats << v.toString();
        m_user.insert(it.key(), whats);
    }
}

void NodeLibraryView::saveCategories() const
{
    QJsonObject out;
    for (auto it = m_user.cbegin(); it != m_user.cend(); ++it)
        out[it.key()] = QJsonArray::fromStringList(it.value());
    QSettings s(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
    s.setValue(QStringLiteral("nodeLibrary/categories"), QJsonDocument(out).toJson(QJsonDocument::Compact));
}

void NodeLibraryView::fillCategories(QString const& current)
{
    // The kinds there are, then the user's own (in italics).
    QSignalBlocker const quiet(m_categories);
    m_categories->clear();
    m_categories->addItems({tr("All"), tr("Deformation"), tr("Filter"), tr("Group"), tr("Image"), tr("Move"), tr("Sound"), tr("Output"), tr("Particle"), tr("Generator"), tr("Combine"), tr("Misc"), tr("Blur"), tr("Colour-Correct"), tr("Light"), tr("Timing"), tr("Templates")});
    for (auto it = m_user.cbegin(); it != m_user.cend(); ++it) {
        QListWidgetItem* const item = new QListWidgetItem(it.key(), m_categories);
        QFont italic = item->font();
        italic.setItalic(true);
        item->setFont(italic);
        item->setData(Qt::UserRole, true);
    }
    QList<QListWidgetItem*> const found = current.isEmpty() ? QList<QListWidgetItem*>() : m_categories->findItems(current, Qt::MatchExactly);
    m_categories->setCurrentItem(found.isEmpty() ? m_categories->item(0) : found.first());
    if (m_search)
        filter(m_search->text());
}

QString NodeLibraryView::currentCategory() const
{
    return m_categories && m_categories->currentItem() ? m_categories->currentItem()->text() : QString();
}

QString NodeLibraryView::currentWhat() const
{
    return m_list->currentItem() ? m_list->currentItem()->data(Qt::UserRole).toString() : QString();
}

void NodeLibraryView::showCategory(QString const& name)
{
    fillCategories(name);
}

bool NodeLibraryView::addCategory(QString const& name)
{
    QString const wanted = name.trimmed();
    if (wanted.isEmpty() || m_user.contains(wanted) || !m_categories->findItems(wanted, Qt::MatchFixedString).isEmpty())
        return false;
    m_user.insert(wanted, {});
    saveCategories();
    fillCategories(wanted);
    return true;
}

bool NodeLibraryView::renameCategory(QString const& from, QString const& to)
{
    QString const wanted = to.trimmed();
    if (!m_user.contains(from) || wanted.isEmpty() || (wanted != from && (m_user.contains(wanted) || !m_categories->findItems(wanted, Qt::MatchFixedString).isEmpty())))
        return false;
    QStringList const whats = m_user.take(from);
    m_user.insert(wanted, whats);
    saveCategories();
    fillCategories(wanted);
    return true;
}

bool NodeLibraryView::removeCategory(QString const& name)
{
    if (!m_user.remove(name))
        return false;
    saveCategories();
    fillCategories(QString());
    return true;
}

bool NodeLibraryView::putInCategory(QString const& what, QString const& category)
{
    if (what.isEmpty() || !m_user.contains(category) || m_user[category].contains(what))
        return false;
    m_user[category].push_back(what);
    saveCategories();
    filter(m_search->text());
    return true;
}

bool NodeLibraryView::takeFromCategory(QString const& what, QString const& category)
{
    if (!m_user.contains(category) || !m_user[category].removeOne(what))
        return false;
    saveCategories();
    filter(m_search->text());
    return true;
}

void NodeLibraryView::onActionNewCategory()
{
    bool okay = false;
    QString const name = QInputDialog::getText(this, tr("New Category"), tr("Name of the category:"), QLineEdit::Normal, QString(), &okay);
    if (okay && !addCategory(name))
        QMessageBox::information(this, tr("New Category"), tr("There is a category of that name already, or the name is empty."));
}

void NodeLibraryView::onActionRenameCategory()
{
    QString const from = currentCategory();
    if (!m_user.contains(from)) {
        QMessageBox::information(this, tr("Rename Category"), tr("Only categories of your own can be renamed. Choose one in the list on the left."));
        return;
    }
    bool okay = false;
    QString const name = QInputDialog::getText(this, tr("Rename Category"), tr("New name:"), QLineEdit::Normal, from, &okay);
    if (okay && !renameCategory(from, name))
        QMessageBox::information(this, tr("Rename Category"), tr("There is a category of that name already, or the name is empty."));
}

void NodeLibraryView::onActionRemoveCategory()
{
    QString const name = currentCategory();
    if (!m_user.contains(name)) {
        QMessageBox::information(this, tr("Remove Category"), tr("Only categories of your own can be removed. Choose one in the list on the left."));
        return;
    }
    removeCategory(name);
}

void NodeLibraryView::onActionRefresh()
{
    loadCategories();
    fillCategories(currentCategory());
    refreshTemplates();
}

void NodeLibraryView::setTemplateSource(std::function<QStringList()> source)
{
    m_templateSource = std::move(source);
    refreshTemplates();
}

void NodeLibraryView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshTemplates();
}

void NodeLibraryView::refreshTemplates()
{
    // The templates listed before go; those of the Library now come, under a heading of their own, at the end.
    for (int i = m_list->count() - 1; i >= 0; --i)
        if (m_list->item(i)->data(Qt::UserRole + 2).toBool())
            delete m_list->takeItem(i);
    QStringList const paths = m_templateSource ? m_templateSource() : QStringList();
    if (paths.isEmpty()) {
        filter(m_search->text());
        return;
    }
    QListWidgetItem* const heading = new QListWidgetItem(tr("Templates (from the Library)"), m_list);
    heading->setFlags(Qt::NoItemFlags);
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    heading->setForeground(QColor(170, 170, 170));
    heading->setData(Qt::UserRole + 2, true);
    for (QString const& path : paths) {
        QListWidgetItem* const item = new QListWidgetItem(QStringLiteral("    ") + QFileInfo(path).completeBaseName(), m_list);
        item->setData(Qt::UserRole, QStringLiteral("template:") + path);
        item->setData(Qt::UserRole + 1, tr("Templates"));
        item->setData(Qt::UserRole + 2, true);
        item->setToolTip(tr("Template %1: added, it is put in the scene from the current frame.").arg(QDir::toNativeSeparators(path)));
        item->setData(Qt::AccessibleDescriptionRole, item->toolTip());
    }
    filter(m_search->text());
}

void NodeLibraryView::onActionRemoveNode()
{
    // Out of the category of the user's that is shown (the node itself stays in the library).
    if (!takeFromCategory(currentWhat(), currentCategory()))
        QMessageBox::information(this, tr("Remove Node"), tr("Choose a category of your own on the left, then the node to take out of it."));
}

void NodeLibraryView::contextMenuEvent(QContextMenuEvent* event)
{
    QMenu menu(this);
    if (QListWidgetItem* const item = m_list->itemAt(m_list->viewport()->mapFromGlobal(event->globalPos())); item && !item->data(Qt::UserRole).toString().isEmpty()) {
        m_list->setCurrentItem(item);
        QMenu* const into = menu.addMenu(tr("Add to Category"));
        QString const what = item->data(Qt::UserRole).toString();
        for (auto it = m_user.cbegin(); it != m_user.cend(); ++it) {
            QAction* const action = into->addAction(it.key());
            action->setEnabled(!it.value().contains(what));
            connect(action, &QAction::triggered, this, [this, what, name = it.key()] { putInCategory(what, name); });
        }
        into->setEnabled(!m_user.isEmpty());
        menu.addSeparator();
    }
    if (m_sharedMenu)
        if (QMenu* const shared = m_sharedMenu(&menu))
            for (QAction* action : shared->actions())
                menu.addAction(action);
    if (!menu.isEmpty())
        menu.exec(event->globalPos());
}

void NodeLibraryView::add(QString const& what)
{
    if (what.isEmpty())
        return;
    if (what.startsWith(QLatin1String("effect:")))
        emit effectRequested(what.mid(7).toInt());
    else if (what.startsWith(QLatin1String("template:")))
        emit templateRequested(what.mid(9));
    else
        emit actionRequested(what);
}
