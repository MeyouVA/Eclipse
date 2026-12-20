#include "board/ui/BoardLibrary.h"
#include "board/ui/BoardLayerPreview.h"
#include "board/model/BoardDocument.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/Theme.h"

#include <QAbstractButton>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCursor>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QShortcutEvent>
#include <QSignalBlocker>
#include <QToolBar>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString libraryItemType(BoardLayer const& item)
{
    return item.kind == BoardLayer::Kind::Bitmap ? BoardLibrary::tr("Bitmap layer") : BoardLibrary::tr("Vector layer");
}

QString libraryItemHelp(BoardLayer const& item, QString const& type)
{
    return QStringLiteral("<qt><span style=\"white-space:pre-wrap\">%1</span><br>%2</qt>")
        .arg(item.name.toHtmlEscaped(), type.toHtmlEscaped());
}

void dismissLibraryHelp(QWidget const& owner, QString const& text)
{
    if (!text.isEmpty() && QToolTip::isVisible() && QToolTip::text() == text
        && QApplication::widgetAt(QCursor::pos()) == &owner)
        QToolTip::hideText();
}

void dismissRowHelp(QListWidget& list)
{
    if (QToolTip::isVisible()) {
        auto* const view = list.viewport();
        if (auto const* hovered = list.itemAt(view->mapFromGlobal(QCursor::pos())))
            dismissLibraryHelp(*view, hovered->toolTip());
    }
}

}  // namespace

BoardLibrary::BoardLibrary(BoardDocument* document, QWidget* parent)
    : QWidget(parent), m_document(document), m_filter(new QLineEdit(this)),
      m_list(new QListWidget(this)), m_preview(new QLabel(this))
{
    setObjectName(QStringLiteral("BoardLibrary"));
    m_list->setObjectName(QStringLiteral("BoardLibraryItems"));
    m_list->setAccessibleName(tr("Project library items"));
    m_list->setUniformItemSizes(true);
    m_list->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);
    m_list->setTextElideMode(Qt::ElideMiddle);
    m_filter->setObjectName(QStringLiteral("BoardLibraryFilter"));
    m_filter->setAccessibleName(tr("Filter library items by name"));
    m_filter->setAccessibleDescription(tr("Clear the text to remove the filter."));
    m_filter->setPlaceholderText(tr("Filter by name"));
    m_filter->setClearButtonEnabled(true);
    // Qt leaves its built-in clear button unnamed. This field has no other inline buttons.
    auto const inlineButtons = m_filter->findChildren<QAbstractButton*>(QString(), Qt::FindDirectChildrenOnly);
    if (inlineButtons.size() == 1) {
        QString const clearName = tr("Clear Library filter");
        inlineButtons.constFirst()->setAccessibleName(clearName);
        inlineButtons.constFirst()->setToolTip(clearName);
    }
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumHeight(114);
    m_preview->setWordWrap(true);
    auto* tools = new QToolBar(this);
    tools->setIconSize(QSize(16, 16));
    QString const resources = ActionManager::defaultDirectory();
    m_import = tools->addAction(Theme::icon(resources, QStringLiteral("file/open")), tr("Import Images into Library"),
                                this, &BoardLibrary::importRequested);
    m_capture = tools->addAction(Theme::icon(resources, QStringLiteral("timeline/adddrawing")), tr("Add Current Layer to Library"),
                                 this, &BoardLibrary::captureLayer);
    m_place = tools->addAction(Theme::icon(resources, QStringLiteral("edit/paste")), tr("Place in Current Panel"),
                               this, &BoardLibrary::placeItem);
    tools->addSeparator();
    m_rename = tools->addAction(Theme::icon(resources, QStringLiteral("timeline/renamelayer")), tr("Rename Library Item"),
                                this, &BoardLibrary::renameItem);
    m_remove = tools->addAction(Theme::icon(resources, QStringLiteral("edit/delete")), tr("Remove Library Item"),
                                this, &BoardLibrary::removeItem);
    m_import->setObjectName(QStringLiteral("BoardLibraryImport"));
    m_capture->setObjectName(QStringLiteral("BoardLibraryCapture"));
    m_place->setObjectName(QStringLiteral("BoardLibraryPlace"));
    m_remove->setObjectName(QStringLiteral("BoardLibraryRemove"));
    m_list->setContextMenuPolicy(Qt::ActionsContextMenu);
    m_list->addActions({m_place, m_rename, m_remove});

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 3, 4, 4);
    layout->setSpacing(4);
    layout->addWidget(tools);
    layout->addWidget(m_filter);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_preview);
    // Borrow the filter's space from the list's minimum, leaving room for native result rows.
    m_list->setMinimumHeight(std::max(m_list->fontMetrics().height() + 2 * m_list->frameWidth(),
        m_list->minimumSizeHint().height() - m_filter->minimumSizeHint().height() - layout->spacing()));
    connect(m_document, &BoardDocument::projectAboutToReset, this, [this] {
        dismissItemMenu();
        dismissRowHelp(*m_list);
        QSignalBlocker const filterBlock(m_filter);
        QSignalBlocker const listBlock(m_list);
        m_selectionName.clear();
        m_projectSize = {};
        m_filter->clear();
        m_list->clear();
    });
    connect(m_document, &BoardDocument::projectChanged, this, &BoardLibrary::refreshItems);
    connect(m_filter, &QLineEdit::textChanged, this, [this] { rebuildResults(); });
    connect(m_list, &QListWidget::itemSelectionChanged, this, [this] {
        dismissItemMenu();
        int const row = selectedRow();
        m_selectionName = row >= 0 ? m_items.at(row).name : QString();
        refreshSelection();
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, &BoardLibrary::placeItem);
    refreshItems();
}

void BoardLibrary::setPanel(int shot, int panel, int layer)
{
    // A Library menu opened on one panel must not place its item in the next panel during playback.
    if (m_shot != shot || m_panel != panel)
        dismissItemMenu();
    m_shot = shot;
    m_panel = panel;
    m_layer = layer;
    updateActions();
}

void BoardLibrary::selectLastItem()
{
    int const added = int(m_items.size()) - 1;
    for (int row = m_list->count() - 1; row >= 0; --row) {
        auto* const item = m_list->item(row);
        if (item->data(Qt::UserRole).toInt() == added) {
            m_list->setCurrentItem(item);
            break;
        }
    }
}

int BoardLibrary::selectedRow() const
{
    auto const selected = m_list->selectedItems();
    if (selected.size() != 1 || m_items.constData() != m_document->project().library.constData())
        return -1;
    auto const* entry = selected.constFirst();
    bool valid = false;
    int const row = entry->data(Qt::UserRole).toInt(&valid);
    return valid && row >= 0 && row < m_items.size() && m_items.at(row).name == entry->text() ? row : -1;
}

void BoardLibrary::dismissItemMenu()
{
    if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        menu && (menu->parentWidget() == m_list || menu->parentWidget() == m_list->viewport())
        && menu->actions() == m_list->actions()) {
        m_skipStaleContextRelease = QApplication::mouseButtons().testFlag(Qt::RightButton);
        menu->close();
    }
}

void BoardLibrary::guardProjectRemovalShortcut(QAction* action)
{
    if (action)
        action->installEventFilter(this);
}

bool BoardLibrary::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Shortcut && !QApplication::activePopupWidget()) {
        auto const* const action = qobject_cast<QAction*>(watched);
        auto const* const focused = QApplication::focusWidget();
        if (action && action->isEnabled() && (focused == m_list || focused == m_filter)
            && !static_cast<QShortcutEvent const*>(event)->isAmbiguous()) {
            // Only the registered project-removal shortcuts reach this branch.
            // Browsing results or editing their filter is not a project deletion.
            event->accept();
            return true;
        }
    }
    if (watched == m_list && event->type() == QEvent::ShortcutOverride
        && QApplication::focusWidget() == m_list && !QApplication::activePopupWidget() && m_list->count() > 0) {
        auto const& key = *static_cast<QKeyEvent const*>(event);
        if ((key.modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier
            && (key.key() == Qt::Key_Home || key.key() == Qt::Key_End
                || key.key() == Qt::Key_PageUp || key.key() == Qt::Key_PageDown)) {
            // Let the list move to its visible result instead of seeking the project.
            event->accept();
            return true;
        }
    }
    if (watched != m_list->viewport())
        return QWidget::eventFilter(watched, event);
    if (event->type() == QEvent::ContextMenu) {
        auto* const context = static_cast<QContextMenuEvent*>(event);
        // A blank mouse hit names no asset, even if a different row is still selected.
        if (context->reason() == QContextMenuEvent::Mouse && m_list->viewport()->rect().contains(context->pos())
            && !m_list->itemAt(context->pos())) {
            context->accept();
            return true;
        }
    }
    if (m_skipStaleContextRelease
        && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick
            || event->type() == QEvent::MouseButtonRelease)
        && static_cast<QMouseEvent*>(event)->button() == Qt::RightButton) {
        m_skipStaleContextRelease = false;
        if (event->type() == QEvent::MouseButtonRelease) {
            // A closed context menu may return its still-held click to a different result.
            event->accept();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void BoardLibrary::refreshItems()
{
    auto const& project = m_document->project();
    QSize const projectSize(project.width, project.height);
    if (m_items.constData() == project.library.constData() && m_projectSize == projectSize) {
        updateActions();
        return;
    }
    m_projectSize = projectSize;
    m_items = project.library;
    rebuildResults(std::max(0, m_list->currentRow()), true);
}

void BoardLibrary::rebuildResults(int fallback, bool refreshPreview)
{
    dismissItemMenu();
    dismissRowHelp(*m_list);
    QString const query = m_filter->text().trimmed();
    int const before = selectedRow();
    QSignalBlocker const block(m_list);
    m_list->clear();
    QListWidgetItem* remembered = nullptr;
    bool foundSelection = false;
    // Populate only the results so Qt's native keyboard search cannot reach excluded rows.
    for (int row = 0; row < m_items.size(); ++row) {
        auto const& item = m_items.at(row);
        bool const wasSelected = item.name == m_selectionName;
        foundSelection |= wasSelected;
        if (!query.isEmpty() && !item.name.contains(query, Qt::CaseInsensitive))
            continue;
        auto* entry = new QListWidgetItem(item.name, m_list);
        entry->setData(Qt::UserRole, row);
        QString const type = libraryItemType(item);
        entry->setToolTip(libraryItemHelp(item, type));
        entry->setData(Qt::AccessibleDescriptionRole, type);
        if (wasSelected)
            remembered = entry;
    }
    if (!foundSelection)
        m_selectionName.clear();
    // Keep the historical row position for ordinary unfiltered inventory edits.
    // Explicit filter changes pass no fallback and restore only the exact selection.
    if (fallback >= 0 && query.isEmpty() && m_list->count() != 0) {
        remembered = m_list->item(std::min(fallback, m_list->count() - 1));
        m_selectionName = remembered->text();
    }
    if (remembered)
        m_list->setCurrentItem(remembered);
    else
        m_list->selectionModel()->clear();
    int const after = selectedRow();
    if (refreshPreview || before != after || after < 0)
        refreshSelection();
}

void BoardLibrary::refreshSelection()
{
    updateActions();
    QString const previousHelp = m_preview->toolTip();
    int const row = selectedRow();
    if (row >= 0) {
        QSize const preview = m_projectSize.scaled(QSize(192, 108), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
        auto const& item = m_items.at(row);
        QString const type = libraryItemType(item);
        m_preview->setPixmap(boardLayerPreview(m_document->project(), item, preview));
        m_preview->setToolTip(libraryItemHelp(item, type));
        m_preview->setAccessibleName(tr("Selected Library item preview"));
        m_preview->setAccessibleDescription(item.name + u'\n' + type);
    } else {
        m_preview->setToolTip({});
        m_preview->setAccessibleName({});
        m_preview->setAccessibleDescription({});
        m_preview->setText(m_items.isEmpty() ? tr("Import an image or add the current layer to reuse it in other panels.")
            : m_list->count() > 0 ? tr("Select an item to preview it.") : tr("No matching items. Clear the filter to see all items."));
    }
    if (previousHelp != m_preview->toolTip())
        dismissLibraryHelp(*m_preview, previousHelp);
}

void BoardLibrary::updateActions()
{
    bool const projectOpen = !m_document->path().isEmpty();
    bool const hasRoom = m_items.size() < BoardProject::maxLibraryItems;
    auto const* panel = m_document->panel(m_shot, m_panel);
    bool const selected = selectedRow() >= 0;
    m_import->setEnabled(projectOpen && hasRoom);
    m_capture->setEnabled(hasRoom && panel && m_layer >= 0 && m_layer < panel->layers.size());
    m_place->setEnabled(selected && panel);
    m_rename->setEnabled(selected);
    m_remove->setEnabled(selected);
}

void BoardLibrary::captureLayer()
{
    if (!m_capture->isEnabled())
        return;
    if (m_document->addLayerToLibrary(m_shot, m_panel, m_layer))
        selectLastItem();
    else
        QMessageBox::warning(this, tr("Add Current Layer to Library"), tr("This layer could not be added within the project’s limits."));
}

void BoardLibrary::placeItem()
{
    int const row = selectedRow();
    if (row >= 0 && m_place->isEnabled() && !m_document->placeLibraryItem(row, m_shot, m_panel, m_layer))
        QMessageBox::warning(this, tr("Place in Current Panel"), tr("This item could not be placed within the project’s limits."));
}

void BoardLibrary::renameItem()
{
    int const row = selectedRow();
    if (row < 0)
        return;
    QPersistentModelIndex const chosen = m_list->model()->index(m_list->row(m_list->selectedItems().constFirst()), 0);
    QString const oldName = m_items.at(row).name;
    bool accepted = false;
    QString const name = QInputDialog::getText(this, tr("Rename Library Item"), tr("Item name"), QLineEdit::Normal, oldName, &accepted).trimmed();
    if (!accepted || name == oldName || !chosen.isValid() || selectedRow() != row)
        return;
    m_selectionName = name;
    if (!m_document->renameLibraryItem(row, name)) {
        m_selectionName = oldName;
        QMessageBox::information(this, tr("Rename Library Item"),
            tr("Use a unique name of 1–%1 characters that fits within the project’s size limit.").arg(BoardProject::maxLibraryName));
    }
}

void BoardLibrary::removeItem()
{
    if (int const row = selectedRow(); row >= 0)
        m_document->removeLibraryItem(row);
}
