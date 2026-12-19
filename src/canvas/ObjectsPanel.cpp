// Eclipse - the Objects view: the list, kept in step with the drawing and with the selection of the view.
#include "canvas/ObjectsPanel.h"
#include "animation/ui/window/ElidedLabel.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/Theme.h"

#include <QApplication>
#include <QDropEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QShowEvent>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolBar>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>

using DrawingObjects::Ref;

namespace {

constexpr int kThumbnailLimit = 400;
constexpr int kThumbnail = 28;
constexpr int kLayerLockedFlagRole = Qt::UserRole + 32;

QLabel* createObjectsHeading(QWidget* panel, ObjectsPanel::HeadingWidth width)
{
    if (width == ObjectsPanel::HeadingWidth::Natural)
        return new QLabel(panel);
    auto* const heading = new ElidedLabel(panel);
    heading->setWidthMode(ElidedLabel::WidthMode::Readout);
    return heading;
}

QString drawingLayerLockHelp()
{
    return ObjectsPanel::tr("The drawing layer is locked. Unlock the layer to change its objects.");
}

struct DrawingOwner {
    quint64 drawing = 0;
    int layer = 0;
    int symbol = 0;
    bool operator==(DrawingOwner const&) const = default;
};

DrawingOwner ownerOf(Canvas const& canvas, Drawing const& drawing)
{
    auto const& document = *canvas.document();
    return {drawing.editIdentity, document.scene().layers[canvas.currentLayer()].id, document.currentSymbolId()};
}

// An eye or a lock in its column: pressed to change it; dim when off, half when some of a group are.
class FlagDelegate : public QStyledItemDelegate {
public:
    FlagDelegate(QIcon on, QIcon off, QObject* parent, std::function<void(QModelIndex const&)> altClick = {})
        : QStyledItemDelegate(parent), m_on(std::move(on)), m_off(std::move(off)), m_altClick(std::move(altClick)) {}

    void paint(QPainter* painter, QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
        QStyleOptionViewItem item(option);
        initStyleOption(&item, index);
        item.features &= ~QStyleOptionViewItem::HasCheckIndicator;
        item.widget->style()->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget);
        bool const editable = index.flags().testFlag(Qt::ItemIsUserCheckable);
        if (!editable && !index.data(kLayerLockedFlagRole).toBool())
            return;
        int const state = index.data(Qt::CheckStateRole).toInt();
        QRect const box(item.rect.center() - QPoint(6, 6), QSize(14, 14));
        painter->save();
        if (state == Qt::PartiallyChecked)
            painter->setOpacity(0.55);
        if (!editable)
            painter->setOpacity(painter->opacity() * 0.7);
        (state == Qt::Unchecked ? m_off : m_on).paint(painter, box, Qt::AlignCenter, state == Qt::Unchecked ? QIcon::Disabled : QIcon::Normal);
        painter->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel* model, QStyleOptionViewItem const& option, QModelIndex const& index) override
    {
        if (!(index.flags() & Qt::ItemIsUserCheckable) || !(index.flags() & Qt::ItemIsEnabled))
            return false;
        if (event->type() == QEvent::MouseButtonRelease) {
            auto const* mouse = static_cast<QMouseEvent const*>(event);
            if (mouse->button() != Qt::LeftButton || !option.rect.contains(mouse->position().toPoint()))
                return false;
            if (m_altClick && mouse->modifiers().testFlag(Qt::AltModifier)) {
                m_altClick(index);
                return true;
            }
        } else if (event->type() == QEvent::KeyPress) {
            auto const* key = static_cast<QKeyEvent const*>(event);
            if ((key->key() != Qt::Key_Space && key->key() != Qt::Key_Select) || key->modifiers() != Qt::NoModifier)
                return false;
            if (key->isAutoRepeat())
                return true;
        } else {
            // A right press belongs to the tree so its context menu gets the clicked row.
            return (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)
                && static_cast<QMouseEvent const*>(event)->button() == Qt::LeftButton;
        }
        return model->setData(index, index.data(Qt::CheckStateRole).toInt() == Qt::Checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
    }

private:
    QIcon m_on;
    QIcon m_off;
    std::function<void(QModelIndex const&)> m_altClick;
};

// The list: rows dragged up and down are handed on (the drawing is changed and the list made again, never moved by the list).
class ObjectList : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    std::function<void(QList<QTreeWidgetItem*> const&, QTreeWidgetItem*, int)> onDrop;
    std::function<void()> onDelete;
    std::function<void()> onRename;
    DrawingOwner owner;

    void setCurrentFromCanvas(QTreeWidgetItem* item, int column)
    {
        if (state() != EditingState)
            setCurrentItem(item, column, QItemSelectionModel::NoUpdate);
    }

protected:
    void dropEvent(QDropEvent* event) override
    {
        QList<QTreeWidgetItem*> const dragged = selectedItems();
        QTreeWidgetItem* const target = itemAt(event->position().toPoint());
        // As ObjectsPanel::dropped takes it: 0 above the row, 1 below it, 2 onto it.
        int const position = dropIndicatorPosition() == BelowItem ? 1 : dropIndicatorPosition() == OnItem ? 2 : 0;
        event->setDropAction(Qt::IgnoreAction);
        event->accept();
        if (onDrop && target && !dragged.contains(target))
            QTimer::singleShot(0, this, [this, dragged, target, position] { onDrop(dragged, target, position); });
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && onDelete) {
            onDelete();
            return;
        }
        if (event->key() == Qt::Key_F2 && onRename) {
            onRename();
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }
};

QString sheetName(int sheet)
{
    switch (sheet) {
    case Drawing::OverlaySheet:
        return ObjectsPanel::tr("Overlay Art");
    case Drawing::LineSheet:
        return ObjectsPanel::tr("Line Art");
    case Drawing::ColourSheet:
        return ObjectsPanel::tr("Colour Art");
    case Drawing::UnderlaySheet:
        return ObjectsPanel::tr("Underlay Art");
    default:
        return ObjectsPanel::tr("Pictures Beneath");
    }
}

QString sheetIcon(int sheet)
{
    switch (sheet) {
    case Drawing::OverlaySheet:
        return QStringLiteral("art/overlay");
    case Drawing::ColourSheet:
        return QStringLiteral("art/colour");
    case Drawing::UnderlaySheet:
        return QStringLiteral("art/underlay");
    default:
        return QStringLiteral("art/line");
    }
}

Qt::CheckState stateOf(int on, int all)
{
    return on == 0 ? Qt::Unchecked : on == all ? Qt::Checked : Qt::PartiallyChecked;
}

}  // namespace

ObjectsPanel::ObjectsPanel(QWidget* parent)
    : ObjectsPanel(parent, HeadingWidth::Natural)
{
}

ObjectsPanel::ObjectsPanel(QWidget* parent, HeadingWidth width)
    : QWidget(parent), m_list(new ObjectList(this)), m_heading(createObjectsHeading(this, width))
{
    setObjectName(QStringLiteral("ObjectsPanel"));
    auto* list = static_cast<ObjectList*>(m_list);
    m_list->setObjectName(QStringLiteral("ObjectsList"));
    m_list->setAccessibleName(tr("Drawing objects"));
    m_list->setColumnCount(3);
    m_list->setHeaderLabels({tr("Visible"), tr("Locked"), tr("Object")});
    m_list->setHeaderHidden(true);
    m_list->setTreePosition(NameColumn);
    m_list->setIndentation(14);
    m_list->setUniformRowHeights(true);
    m_list->setIconSize(QSize(kThumbnail, kThumbnail));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->header()->setStretchLastSection(true);
    m_list->header()->setMinimumSectionSize(18);
    for (int column : {int(VisibleColumn), int(LockColumn)}) {
        m_list->header()->setSectionResizeMode(column, QHeaderView::Fixed);
        m_list->setColumnWidth(column, 22);
    }
    QString const icons = ActionManager::defaultDirectory();
    QIcon const eye = Theme::icon(icons, QStringLiteral("timeline/enable"));
    m_list->setItemDelegateForColumn(VisibleColumn, new FlagDelegate(eye, eye, m_list, [this](QModelIndex const& index) {
        showOnly(refsOf(m_list->itemFromIndex(index)));
    }));
    m_list->setItemDelegateForColumn(LockColumn, new FlagDelegate(Theme::icon(icons, QStringLiteral("timeline/lock")),
                                                                  Theme::icon(icons, QStringLiteral("timeline/unlock")), m_list));

    m_heading->setObjectName(QStringLiteral("ObjectsHeading"));
    m_heading->setContentsMargins(6, 3, 6, 3);
    m_heading->setTextFormat(Qt::PlainText);

    auto* tools = new QToolBar(this);
    tools->setObjectName(QStringLiteral("ObjectsTools"));
    tools->setIconSize(QSize(16, 16));
    auto command = [this, tools, &icons](QString const& text, char const* icon, std::function<void()> run) {
        QAction* action = tools->addAction(Theme::icon(icons, QLatin1String(icon)), text);
        action->setToolTip(text);
        connect(action, &QAction::triggered, this, std::move(run));
        return action;
    };
    auto* space = new QWidget(tools);
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tools->addWidget(space);
    m_group = command(tr("Group Objects"), "anim/groupart", [this] { groupChosen(); });
    m_ungroup = command(tr("Ungroup Objects"), "anim/ungroupart", [this] { ungroupChosen(); });
    m_up = command(tr("Move Object Up"), "timeline/layerup", [this] { moveChosen(1); });
    m_down = command(tr("Move Object Down"), "timeline/layerdown", [this] { moveChosen(-1); });
    m_delete = command(tr("Delete Objects"), "edit/delete", [this] { deleteChosen(); });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, 0, 1, 0);
    layout->setSpacing(0);
    layout->addWidget(m_heading);
    layout->addWidget(m_list, 1);
    layout->addWidget(tools);

    list->onDrop = [this](QList<QTreeWidgetItem*> const& dragged, QTreeWidgetItem* target, int position) { dropped(dragged, target, position); };
    list->onDelete = [this] { deleteChosen(); };
    list->onRename = [this] { renameChosen(); };
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this] {
        updateActions();
        if (!m_syncing)
            pushSelection();
    });
    connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (!m_syncing)
            flagChanged(item, column);
    });
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (column == NameColumn && item->data(0, RowRole).toInt() == ObjectRow)
            m_list->editItem(item, NameColumn);
    });
    auto remember = [this](QTreeWidgetItem* item, bool collapsed) {
        if (m_syncing)
            return;
        QString const key = item->data(0, KeyRole).toString();
        if (collapsed)
            m_collapsed.insert(key);
        else
            m_collapsed.remove(key);
    };
    connect(m_list, &QTreeWidget::itemCollapsed, this, [remember](QTreeWidgetItem* item) { remember(item, true); });
    connect(m_list, &QTreeWidget::itemExpanded, this, [remember](QTreeWidgetItem* item) { remember(item, false); });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](QPoint at) {
        QMenu menu(this);
        populateMenu(&menu);
        menu.exec(m_list->viewport()->mapToGlobal(at));
    });
    rebuild();
}

void ObjectsPanel::setCanvas(Canvas* canvas)
{
    for (auto const& connection : std::as_const(m_connections))
        disconnect(connection);
    m_connections.clear();
    auto* const list = static_cast<ObjectList*>(m_list);
    bool const changedCanvas = m_canvas != canvas;
    m_canvas = canvas;
    auto stale = [this] {
        scheduleRefresh();
        if (!rowsMatchDrawing())
            updateActions();
    };
    // Project and symbol changes can reuse the same layer and drawing keys.
    auto replaceScene = [list, stale] {
        list->owner = {};
        stale();
    };
    if (changedCanvas)
        replaceScene();
    else
        scheduleRefresh();
    if (canvas) {
        m_connections << connect(canvas, &Canvas::currentCellChanged, this, stale);
        m_connections << connect(canvas, &Canvas::artChanged, this, stale);
        m_connections << connect(canvas, &Canvas::selectionChanged, this, [this] { syncFromCanvas(chosen()); });
        m_connections << connect(canvas->document(), &Document::changed, this, stale);
        m_connections << connect(canvas->document(), &Document::resetDone, this, replaceScene);
        m_connections << connect(canvas->document(), &Document::levelChanged, this, replaceScene);
        m_connections << connect(canvas, &QObject::destroyed, this, [this, list] {
            list->owner = {};
            scheduleRefresh();
        });
    }
}

Canvas* ObjectsPanel::canvas() const
{
    return m_canvas;
}

void ObjectsPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (m_dirty)
        scheduleRefresh();
}

void ObjectsPanel::scheduleRefresh()
{
    m_dirty = true;
    if (m_scheduled)
        return;
    m_scheduled = true;
    QTimer::singleShot(0, this, [this] {
        m_scheduled = false;
        if (isVisible())
            rebuild();
    });
}

void ObjectsPanel::refresh()
{
    rebuild();
}

Drawing const* ObjectsPanel::drawing() const
{
    if (!m_canvas)
        return nullptr;
    Scene const& scene = m_canvas->document()->scene();
    int const layer = m_canvas->currentLayer(), frame = m_canvas->currentFrame();
    if (layer < 0 || layer >= scene.layers.size() || !scene.layers[layer].holdsDrawings())
        return nullptr;
    int const index = scene.layers[layer].drawingAt(frame);
    return index == Layer::kNoDrawing || index < 0 || index >= scene.layers[layer].drawings.size() ? nullptr : &scene.layers[layer].drawings[index];
}

void ObjectsPanel::describeFlags(QTreeWidgetItem* item) const
{
    QString const name = item->text(NameColumn);
    auto const visible = item->checkState(VisibleColumn);
    auto const locked = item->checkState(LockColumn);
    item->setData(NameColumn, Qt::AccessibleDescriptionRole, tr("Object visibility: %1. Object lock: %2.")
        .arg(visible == Qt::Checked ? tr("Visible") : visible == Qt::Unchecked ? tr("Hidden") : tr("Partly visible"),
             locked == Qt::Checked ? tr("Locked") : locked == Qt::Unchecked ? tr("Unlocked") : tr("Partly locked")));
    item->setData(VisibleColumn, Qt::AccessibleTextRole,
                  (visible == Qt::Checked ? tr("%1: Visible") : visible == Qt::Unchecked ? tr("%1: Hidden") : tr("%1: Partly visible")).arg(name));
    item->setData(LockColumn, Qt::AccessibleTextRole,
                  (locked == Qt::Checked ? tr("%1: Locked") : locked == Qt::Unchecked ? tr("%1: Unlocked") : tr("%1: Partly locked")).arg(name));
    bool const editable = item->flags().testFlag(Qt::ItemIsUserCheckable);
    bool const layerLocked = !editable && m_canvas->document()->scene().layers[m_canvas->currentLayer()].locked;
    if (layerLocked) {
        item->setData(VisibleColumn, kLayerLockedFlagRole, true);
        item->setData(LockColumn, kLayerLockedFlagRole, true);
    }
    QString const unavailable = layerLocked ? drawingLayerLockHelp() : tr("This drawing cannot be changed here.");
    QString const eyeTip = editable
        ? (visible == Qt::Checked ? tr("Click to hide this artwork, or press Space when this flag has focus.") : tr("Click to show this artwork, or press Space when this flag has focus."))
              + QLatin1Char(' ') + tr("Alt-click shows only this row.")
        : unavailable;
    QString const lockTip = !editable ? unavailable : locked == Qt::Checked
        ? tr("Protected from painting and erasing. Click to unlock, or press Space when this flag has focus.")
        : tr("Click to lock this artwork against painting and erasing, or press Space when this flag has focus.");
    item->setToolTip(VisibleColumn, eyeTip);
    item->setToolTip(LockColumn, lockTip);
    item->setData(VisibleColumn, Qt::AccessibleDescriptionRole, eyeTip);
    item->setData(LockColumn, Qt::AccessibleDescriptionRole, lockTip);
}

bool ObjectsPanel::rowsMatchDrawing() const
{
    auto const* const d = drawing();
    return d && d->editIdentity && static_cast<ObjectList const*>(m_list)->owner == ownerOf(*m_canvas, *d);
}

void ObjectsPanel::setDrawingHeading(QString const& text)
{
    auto* const readout = dynamic_cast<ElidedLabel*>(m_heading);
    if (!readout) {
        m_heading->setText(text);
        return;
    }
    if (readout->fullText() == text)
        return;
    if (!readout->toolTip().isEmpty() && QToolTip::text() == readout->toolTip())
        QToolTip::hideText();
    readout->setFullText(text, QStringLiteral("<qt>%1</qt>").arg(text.toHtmlEscaped()));
}

void ObjectsPanel::rebuild()
{
    m_dirty = false;
    QScopedValueRollback<bool> const syncing(m_syncing, true);
    auto* const list = static_cast<ObjectList*>(m_list);
    Drawing const* const d = drawing();
    bool const layerLocked = d && m_canvas->document()->scene().layers[m_canvas->currentLayer()].locked;
    bool const editable = d && m_canvas->canEditCurrentDrawing();
    QString const help = !d ? QString() : layerLocked ? drawingLayerLockHelp()
        : editable ? tr("Use Up or Down to choose objects. Press the Menu key for Show, Hide, Lock and Unlock.")
                   : tr("This drawing cannot be changed here.");
    if (m_list->accessibleDescription() != help)
        m_list->setAccessibleDescription(help);
    DrawingOwner const owner = d ? ownerOf(*m_canvas, *d) : DrawingOwner{};
    bool const sameOwner = owner.drawing && list->owner == owner;
    int const scrolled = m_list->verticalScrollBar()->value();
    QVector<Ref> const before = sameOwner ? chosen() : QVector<Ref>{};
    int const column = m_list->currentColumn();
    QTreeWidgetItem const* const active = sameOwner ? m_list->currentItem() : nullptr;
    QString const key = active ? active->data(0, KeyRole).toString() : QString();
    Ref const refAtFocus = active && active->data(0, RowRole).toInt() == ObjectRow
        ? Ref{active->data(0, SheetRole).toInt(), active->data(0, KindRole).toInt(), active->data(0, IndexRole).toInt()} : Ref{};
    m_list->clear();
    QString heading;
    if (!m_canvas) {
        heading = tr("No view");
    } else if (!d) {
        Scene const& scene = m_canvas->document()->scene();
        int const layer = m_canvas->currentLayer();
        bool const named = layer >= 0 && layer < scene.layers.size();
        heading = named ? tr("%1: no drawing on this frame").arg(scene.layers[layer].name) : tr("No layer chosen");
    } else {
        Scene const& scene = m_canvas->document()->scene();
        Layer const& layer = scene.layers[m_canvas->currentLayer()];
        int const index = layer.drawingAt(m_canvas->currentFrame());
        QString const drawingName = d->name.isEmpty() ? QString::number(index + 1) : d->name;
        heading = tr("%1  ·  Drawing %2").arg(layer.name, drawingName);
        Qt::ItemFlags const base = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        Qt::ItemFlags const flags = editable ? base | Qt::ItemIsUserCheckable : base;
        QString const icons = ActionManager::defaultDirectory();
        int thumbnails = 0;
        for (int sheet : DrawingObjects::sheetsTopDown()) {
            QVector<Ref> const bottomUp = DrawingObjects::stack(*d, sheet);
            if (bottomUp.isEmpty())
                continue;
            auto* sheetItem = new QTreeWidgetItem(m_list);
            sheetItem->setText(NameColumn, sheetName(sheet));
            sheetItem->setIcon(NameColumn, Theme::icon(icons, sheetIcon(sheet)));
            sheetItem->setData(0, RowRole, SheetRow);
            sheetItem->setData(0, SheetRole, sheet);
            sheetItem->setData(0, KeyRole, QStringLiteral("sheet:%1").arg(sheet));
            sheetItem->setFlags(flags | Qt::ItemIsDropEnabled);
            QFont bold = sheetItem->font(NameColumn);
            bold.setBold(true);
            sheetItem->setFont(NameColumn, bold);
            QHash<int, QTreeWidgetItem*> groups;
            int shown = 0, locked = 0;
            for (auto it = bottomUp.crbegin(); it != bottomUp.crend(); ++it) {
                Ref const& ref = *it;
                QTreeWidgetItem* parent = sheetItem;
                if (int const group = DrawingObjects::group(*d, ref); group != 0) {
                    QTreeWidgetItem*& groupItem = groups[group];
                    if (!groupItem) {
                        groupItem = new QTreeWidgetItem(sheetItem);
                        groupItem->setText(NameColumn, tr("Group %1").arg(group));
                        groupItem->setIcon(NameColumn, Theme::icon(icons, QStringLiteral("anim/groupart")));
                        groupItem->setData(0, RowRole, GroupRow);
                        groupItem->setData(0, SheetRole, sheet);
                        groupItem->setData(0, GroupRole, group);
                        groupItem->setData(0, KeyRole, QStringLiteral("group:%1:%2").arg(sheet).arg(group));
                        groupItem->setFlags(flags | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
                    }
                    parent = groupItem;
                }
                auto* item = new QTreeWidgetItem(parent);
                item->setText(NameColumn, DrawingObjects::displayName(*d, ref));
                item->setToolTip(NameColumn, item->text(NameColumn));
                item->setData(0, RowRole, ObjectRow);
                item->setData(0, SheetRole, ref.sheet);
                item->setData(0, KindRole, ref.kind);
                item->setData(0, IndexRole, ref.index);
                bool const movable = DrawingObjects::movable(*d, ref);
                item->setFlags(flags | (editable ? Qt::ItemIsEditable : Qt::NoItemFlags) | (movable ? Qt::ItemIsDragEnabled : Qt::NoItemFlags));
                item->setCheckState(VisibleColumn, DrawingObjects::hidden(*d, ref) ? Qt::Unchecked : Qt::Checked);
                item->setCheckState(LockColumn, DrawingObjects::locked(*d, ref) ? Qt::Checked : Qt::Unchecked);
                describeFlags(item);
                if (thumbnails++ < kThumbnailLimit)
                    item->setIcon(NameColumn, thumbnail(*d, ref));
                if (DrawingObjects::hidden(*d, ref))
                    item->setForeground(NameColumn, palette().color(QPalette::Disabled, QPalette::Text));
                shown += DrawingObjects::hidden(*d, ref) ? 0 : 1;
                locked += DrawingObjects::locked(*d, ref) ? 1 : 0;
            }
            for (QTreeWidgetItem* groupItem : std::as_const(groups)) {
                int on = 0, fixed = 0;
                for (int i = 0; i < groupItem->childCount(); ++i) {
                    on += groupItem->child(i)->checkState(VisibleColumn) == Qt::Checked ? 1 : 0;
                    fixed += groupItem->child(i)->checkState(LockColumn) == Qt::Checked ? 1 : 0;
                }
                groupItem->setCheckState(VisibleColumn, stateOf(on, groupItem->childCount()));
                groupItem->setCheckState(LockColumn, stateOf(fixed, groupItem->childCount()));
                describeFlags(groupItem);
                groupItem->setExpanded(!m_collapsed.contains(groupItem->data(0, KeyRole).toString()));
            }
            sheetItem->setCheckState(VisibleColumn, stateOf(shown, int(bottomUp.size())));
            sheetItem->setCheckState(LockColumn, stateOf(locked, int(bottomUp.size())));
            describeFlags(sheetItem);
            sheetItem->setExpanded(!m_collapsed.contains(sheetItem->data(0, KeyRole).toString()));
        }
        if (m_list->topLevelItemCount() == 0)
            heading += tr("  (empty)");
    }
    setDrawingHeading(heading);
    list->owner = owner;
    m_list->doItemsLayout();    // lay the rows out now, so the scroll range is right before it is put back
    syncFromCanvas(before, false);
    QTreeWidgetItem* focus = refAtFocus.index >= 0 ? rowOf(refAtFocus) : nullptr;
    if (!key.isEmpty())
        for (QTreeWidgetItemIterator it(m_list); *it; ++it)
            if ((*it)->data(0, KeyRole).toString() == key) {
                focus = *it;
                break;
            }
    if (focus && column >= 0) {
        m_list->setCurrentItem(focus, column, QItemSelectionModel::NoUpdate);
    } else if (d && !sameOwner) {
        QVector<Ref> const selected = m_canvas->selectedObjects();
        if (selected.size() == 1)
            if (auto* const picked = rowOf(selected.first()))
                list->setCurrentFromCanvas(picked, NameColumn);
    }
    m_list->verticalScrollBar()->setValue(scrolled);
    updateActions();
}

QIcon ObjectsPanel::thumbnail(Drawing const& d, Ref const& ref) const
{
    Drawing alone;
    QRectF bounds;
    if (ref.kind == Ref::PictureKind) {
        Picture picture = d.pictures[ref.index];
        picture.hidden = false;
        bounds = picture.bounds();
        alone.pictures.push_back(picture);
    } else if (ref.kind == Ref::FillKind) {
        Fill fill = d.fillsOf(ref.sheet)[ref.index];
        fill.hidden = false;
        bounds = fill.bounds();
        alone.fillsOf(ref.sheet).push_back(fill);
    } else {
        Stroke stroke = d.strokesOf(ref.sheet)[ref.index];
        stroke.hidden = false;
        bounds = stroke.bounds().adjusted(-stroke.width / 2.0, -stroke.width / 2.0, stroke.width / 2.0, stroke.width / 2.0);
        alone.strokesOf(ref.sheet).push_back(stroke);
    }
    double const ratio = devicePixelRatioF();
    QPixmap pixmap(QSize(kThumbnail, kThumbnail) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(QColor(255, 255, 255, 235));
    if (bounds.width() > 1e-6 || bounds.height() > 1e-6) {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        double const room = kThumbnail - 4.0;
        double const scale = room / std::max({bounds.width(), bounds.height(), 1e-6});
        painter.translate(kThumbnail / 2.0, kThumbnail / 2.0);
        painter.scale(scale, scale);
        painter.translate(-bounds.center());
        Canvas::paintDrawing(painter, m_canvas->document()->scene(), alone, 1.0);
        painter.resetTransform();
        painter.setPen(QColor(0, 0, 0, 60));
        painter.drawRect(QRectF(0.5, 0.5, kThumbnail - 1.0, kThumbnail - 1.0));
    }
    return QIcon(pixmap);
}

QVector<Ref> ObjectsPanel::refsOf(QTreeWidgetItem const* item) const
{
    QVector<Ref> refs;
    if (!item)
        return refs;
    if (item->data(0, RowRole).toInt() == ObjectRow) {
        refs.push_back({item->data(0, SheetRole).toInt(), item->data(0, KindRole).toInt(), item->data(0, IndexRole).toInt()});
        return refs;
    }
    for (int i = 0; i < item->childCount(); ++i)
        for (Ref const& ref : refsOf(item->child(i)))
            if (!refs.contains(ref))
                refs.push_back(ref);
    return refs;
}

QVector<Ref> ObjectsPanel::chosen() const
{
    if (!rowsMatchDrawing())
        return {};
    QVector<Ref> refs;
    for (QTreeWidgetItem const* item : m_list->selectedItems())
        for (Ref const& ref : refsOf(item))
            if (!refs.contains(ref))
                refs.push_back(ref);
    return refs;
}

QTreeWidgetItem* ObjectsPanel::rowOf(Ref const& ref) const
{
    for (QTreeWidgetItemIterator it(m_list); *it; ++it)
        if ((*it)->data(0, RowRole).toInt() == ObjectRow && (*it)->data(0, SheetRole).toInt() == ref.sheet
            && (*it)->data(0, KindRole).toInt() == ref.kind && (*it)->data(0, IndexRole).toInt() == ref.index)
            return *it;
    return nullptr;
}

void ObjectsPanel::syncFromCanvas(QVector<Ref> const& kept, bool reveal)
{
    if (m_dirty || !rowsMatchDrawing())
        return;
    bool const followCurrent = reveal && !m_syncing;
    QScopedValueRollback<bool> const syncing(m_syncing, true);
    QVector<Ref> const selected = m_canvas->selectedObjects();
    Drawing const* const d = drawing();
    m_list->clearSelection();
    QTreeWidgetItem* first = nullptr;
    auto choose = [&first](QTreeWidgetItem* row) {
        if (!row)
            return;
        row->setSelected(true);
        first = first ? first : row;
    };
    for (Ref const& ref : selected)
        choose(rowOf(ref));
    // Follow a new single Canvas pick, not rows retained just for the Objects panel.
    if (followCurrent && selected.size() == 1 && first && first != m_list->currentItem()) {
        Ref const& picked = selected.first();
        auto const otherPicked = [d, &picked](Ref const& ref) {
            return d && ref != picked && DrawingObjects::pickable(*d, ref);
        };
        if (!kept.contains(picked) || std::ranges::any_of(kept, otherPicked))
            static_cast<ObjectList*>(m_list)->setCurrentFromCanvas(first, NameColumn);
    }
    if (d)
        for (Ref const& ref : kept)
            if (!DrawingObjects::pickable(*d, ref))
                choose(rowOf(ref));
    if (first && reveal)
        m_list->scrollToItem(first);
    updateActions();
}

void ObjectsPanel::pushSelection()
{
    if (!rowsMatchDrawing())
        return;
    Drawing const* const d = drawing();
    QVector<Ref> refs = chosen();
    if (d)
        refs.removeIf([d](Ref const& ref) { return !DrawingObjects::pickable(*d, ref); });
    QScopedValueRollback<bool> const syncing(m_syncing, true);
    m_canvas->selectObjects(refs);
}

void ObjectsPanel::updateActions()
{
    Drawing const* const d = drawing();
    bool const editable = d && m_canvas && m_canvas->canEditCurrentDrawing();
    QVector<Ref> const refs = chosen();
    bool grouped = false, groupable = false, movable = false;
    QSet<int> sheets;
    for (Ref const& ref : refs) {
        sheets.insert(ref.sheet);
        grouped = grouped || (d && DrawingObjects::group(*d, ref) != 0);
        groupable = groupable || ref.kind != Ref::PictureKind;
        movable = movable || (d && DrawingObjects::movable(*d, ref));
    }
    m_group->setEnabled(editable && groupable && refs.size() >= 2 && sheets.size() == 1);
    m_ungroup->setEnabled(editable && grouped);
    m_up->setEnabled(editable && movable && sheets.size() == 1);
    m_down->setEnabled(editable && movable && sheets.size() == 1);
    m_delete->setEnabled(editable && !refs.isEmpty());
}

void ObjectsPanel::populateMenu(QMenu* menu)
{
    QVector<Ref> const refs = chosen();
    Drawing const* const d = drawing();
    bool const editable = d && rowsMatchDrawing() && m_canvas->canEditCurrentDrawing();
    bool const any = editable && !refs.isEmpty();
    auto add = [this, menu](QString const& text, bool enabled, std::function<void()> run) {
        QAction* action = menu->addAction(text);
        action->setEnabled(enabled);
        connect(action, &QAction::triggered, this, std::move(run));
        return action;
    };
    add(tr("Rename..."), any && refs.size() == 1, [this] { renameChosen(); });
    menu->addSeparator();
    add(tr("&Show"), any, [this] { setChosenHidden(false); });
    add(tr("&Hide"), any, [this] { setChosenHidden(true); });
    add(tr("Show Only These"), any, [this] { showOnlyChosen(); });
    add(tr("Show All"), editable && d && DrawingObjects::anyHidden(*d), [this] { showAll(); });
    menu->addSeparator();
    add(tr("&Lock"), any, [this] { setChosenLocked(true); });
    add(tr("&Unlock"), any, [this] { setChosenLocked(false); });
    menu->addSeparator();
    menu->addAction(m_group);
    menu->addAction(m_ungroup);
    menu->addSeparator();
    add(tr("Bring to Front"), m_up->isEnabled(), [this] { moveChosen(kToFront); });
    menu->addAction(m_up);
    menu->addAction(m_down);
    add(tr("Send to Back"), m_down->isEnabled(), [this] { moveChosen(kToBack); });
    menu->addSeparator();
    menu->addAction(m_delete);
}
