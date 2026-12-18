#include "board/ui/BoardWindow.h"
#include "board/ui/BoardDockTitle.h"
#include "board/ui/BoardLayers.h"
#include "board/ui/BoardLibrary.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardTimeline.h"
#include "board/ui/BoardCaptions.h"
#include "canvas/ObjectsPanel.h"
#include "actions/manager/ActionManager.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QKeyEvent>
#include <QListView>
#include <QMenu>
#include <QPointer>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>

#include <initializer_list>

namespace {
void focusInside(QWidget* target)
{
    if (target->focusPolicy() != Qt::NoFocus) {
        target->setFocus(Qt::OtherFocusReason);
        return;
    }
    for (auto* child : target->findChildren<QWidget*>())
        if (child->isVisible() && child->isEnabled() && (child->focusPolicy() & Qt::TabFocus)) {
            child->setFocus(Qt::OtherFocusReason);
            return;
        }
}

struct ViewDock {
    char const* view;
    char const* action;
};
constexpr ViewDock viewDocks[]{{"thumbnails", "BoardViewThumbnails"}, {"layers", "BoardViewLayers"}, {"objects", "BoardViewObjects"},
                               {"inspector", "BoardViewInspector"}, {"timeline", "BoardViewTimeline"}};

class BoardDockTabContext final : public QObject {
public:
    BoardDockTabContext(QMainWindow* window, std::initializer_list<QDockWidget*> docks)
        : QObject(window), m_window(window)
    {
        for (auto* dock : docks)
            m_docks << dock;
        m_window->installEventFilter(this);
        watchBarsSoon();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == m_window) {
            if (event->type() == QEvent::ChildAdded || event->type() == QEvent::Show)
                watchBarsSoon();
            return false;
        }
        auto* const tabs = qobject_cast<QTabBar*>(watched);
        if (!tabs || tabs->parentWidget() != m_window || !tabs->isVisible())
            return false;

        QPoint anchor;
        int index = -1;
        if (event->type() == QEvent::ContextMenu) {
            auto const* context = static_cast<QContextMenuEvent*>(event);
            if (context->reason() == QContextMenuEvent::Mouse && !tabs->childAt(context->pos())) {
                index = tabs->tabAt(context->pos());
                anchor = context->globalPos();
            } else if (context->reason() == QContextMenuEvent::Keyboard && tabs->hasFocus()) {
                index = tabs->currentIndex();
                anchor = keyboardAnchor(*tabs);
            }
        } else if (event->type() == QEvent::KeyPress && tabs->hasFocus()) {
            auto const* key = static_cast<QKeyEvent*>(event);
            if ((key->key() == Qt::Key_Menu && key->modifiers() == Qt::NoModifier)
                || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier)) {
                index = tabs->currentIndex();
                anchor = keyboardAnchor(*tabs);
            }
        }
        if (index < 0)
            return false;
        auto const docks = liveGroup(*tabs);
        if (index >= docks.size())
            return false;
        showMenu(tabs, docks, index, anchor);
        event->accept();
        return true;
    }

private:
    void watchBarsSoon()
    {
        if (m_pending)
            return;
        m_pending = true;
        // ChildAdded can arrive before Qt has finished constructing its tab bar.
        QTimer::singleShot(0, this, [this] {
            m_pending = false;
            for (auto* tabs : m_window->findChildren<QTabBar*>(QString(), Qt::FindDirectChildrenOnly))
                tabs->installEventFilter(this);
        });
    }

    QList<QDockWidget*> liveGroup(QTabBar const& tabs) const
    {
        if (tabs.parentWidget() != m_window || !tabs.isVisible() || tabs.count() < 2)
            return {};
        // Dock tabs are direct children; Inspector pages are not. Match all
        // displayed labels to one unambiguous live dock group without relying
        // on Qt's internal tab names, indices or tabData representation.
        QList<QDockWidget*> matched;
        for (int i = 0; i < tabs.count(); ++i) {
            QDockWidget* match = nullptr;
            for (auto const& dock : m_docks) {
                if (!dock || dock->isHidden() || dock->isFloating() || dock->windowTitle() != tabs.tabText(i))
                    continue;
                if (match)
                    return {};
                match = dock;
            }
            if (!match || matched.contains(match))
                return {};
            matched << match;
        }
        auto const peers = m_window->tabifiedDockWidgets(matched.first());
        for (auto* dock : matched)
            if (dock != matched.first() && !peers.contains(dock))
                return {};
        for (auto* peer : peers)
            if (!peer->isHidden() && !peer->isFloating() && !matched.contains(peer))
                return {};
        return matched;
    }

    static QPoint keyboardAnchor(QTabBar const& tabs)
    {
        auto const rect = tabs.tabRect(tabs.currentIndex()).intersected(tabs.rect());
        return tabs.mapToGlobal(rect.bottomLeft() + QPoint(0, 1));
    }

    void showMenu(QTabBar* tabs, QList<QDockWidget*> const& docks, int index, QPoint const& anchor)
    {
        auto* const dock = docks.at(index);
        auto* const menu = new QMenu(tabs);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setObjectName(QStringLiteral("BoardDockTabMenu"));
        menu->setAccessibleName(BoardWindow::tr("%1 tab options").arg(dock->windowTitle()));
        auto* const heading = menu->addAction(QString(dock->windowTitle()).replace(u'&', QStringLiteral("&&")));
        heading->setEnabled(false);
        menu->addSeparator();
        auto const [floating, close] = BoardDockTitle::addDockActions(*menu, *dock);
        floating->setEnabled(dock->features().testFlag(QDockWidget::DockWidgetFloatable));
        close->setEnabled(dock->features().testFlag(QDockWidget::DockWidgetClosable));

        auto const isCurrent = [this, tab = QPointer<QTabBar>(tabs), docks] {
            return tab && liveGroup(*tab) == docks;
        };
        connect(floating, &QAction::triggered, dock, [dock, tabs, docks, isCurrent] {
            if (!isCurrent() || !dock->features().testFlag(QDockWidget::DockWidgetFloatable))
                return;
            QPointer<QDockWidget> const previous = docks.value(tabs->currentIndex());
            // Qt parks inactive dock widgets away from the window. Raise the
            // target for the native Float operation, then retain the old front.
            dock->raise();
            dock->setFloating(true);
            if (previous && previous != dock && !previous->isHidden() && !previous->isFloating())
                previous->raise();
        });
        connect(close, &QAction::triggered, dock, [dock, isCurrent] {
            if (isCurrent() && dock->features().testFlag(QDockWidget::DockWidgetClosable))
                dock->close();
        });
        menu->popup(anchor);
    }

    QMainWindow* const m_window;
    QList<QPointer<QDockWidget>> m_docks;
    bool m_pending = false;
};
}

QDockWidget* BoardWindow::dockFor(QString const& view) const
{
    if (view == QLatin1String("layers"))
        return m_layerDock;
    if (view == QLatin1String("objects"))
        return m_objectsDock;
    if (view == QLatin1String("inspector"))
        return m_captionDock;
    if (view == QLatin1String("timeline"))
        return m_timelineDock;
    return m_thumbnailDock;
}

void BoardWindow::buildViewMenus()
{
    auto addActions = [this](QMenu* menu, std::initializer_list<char const*> ids) {
        for (auto const* id : ids) {
            if (!id)
                menu->addSeparator();
            else if (auto* action = m_actions->action(QLatin1String(id)))
                menu->addAction(action);
        }
    };
    m_thumbnailDock->setTitleBarWidget(new BoardDockTitle(m_thumbnailDock, [addActions](QMenu* menu) {
        addActions(menu, {"BoardNewPanel", "BoardNewScene", "BoardDuplicatePanel", "BoardRemovePanel", nullptr, "BoardRefreshThumbnails"});
    }));
    m_layerDock->setTitleBarWidget(new BoardDockTitle(m_layerDock, [this](QMenu* menu) { m_layers->populateMenu(menu); }));
    m_objectsDock->setTitleBarWidget(new BoardDockTitle(m_objectsDock, [this](QMenu* menu) { m_objects->populateMenu(menu); }));
    m_captionDock->setTitleBarWidget(new BoardDockTitle(m_captionDock, [this, addActions](QMenu* menu) {
        for (int i = 0; i < m_inspectorTabs->count(); ++i) {
            QAction* tab = menu->addAction(m_inspectorTabs->tabText(i));
            tab->setCheckable(true);
            tab->setChecked(i == m_inspectorTabs->currentIndex());
            connect(tab, &QAction::triggered, m_inspectorTabs, [tabs = m_inspectorTabs, i] { tabs->setCurrentIndex(i); });
        }
        menu->addSeparator();
        addActions(menu, {"BoardCaptionAdd", "BoardCaptionRemove", "BoardFindCaption"});
    }));
    m_timelineDock->setTitleBarWidget(new BoardDockTitle(m_timelineDock, [addActions](QMenu* menu) {
        addActions(menu, {"BoardTimelineZoomIn", "BoardTimelineZoomOut", nullptr, "BoardPanelDuration", "BoardSoundImport"});
    }));
    for (auto const& entry : viewDocks) {
        QDockWidget* dock = dockFor(QLatin1String(entry.view));
        dock->addActions(actions());
        QString const id = QLatin1String(entry.action);
        m_actions->setChecked(id, !dock->isHidden());
        connect(dock->toggleViewAction(), &QAction::toggled, this, [this, id, dock](bool on) {
            m_actions->setChecked(id, on);
            // Opening a view of a collapsed region by hand ends the collapse.
            if (on && m_collapsedSide.docks.contains(dock)) {
                m_collapsedSide = {};
                m_actions->setChecked(QStringLiteral("BoardCollapseSide"), false);
            }
            if (on && m_collapsedBottom.docks.contains(dock)) {
                m_collapsedBottom = {};
                m_actions->setChecked(QStringLiteral("BoardCollapseBottom"), false);
            }
        });
    }
    new BoardDockTabContext(this, {m_thumbnailDock, m_layerDock, m_objectsDock, m_captionDock, m_timelineDock});
    auto action = [this](char const* id) { return m_actions->action(QLatin1String(id)); };
    m_stage->setViewActions({action("BoardFitStage"), action("BoardCameraGuide"), action("BoardCameraPreview"),
        action("BoardStageZoomOut"), action("BoardStageZoomIn"), action("BoardStageRotateCCW"), action("BoardStageRotateCW"),
        action("BoardStageMirror")});
    m_stage->setViewMenuActions({action("BoardFitStage"), action("BoardStageZoomIn"), action("BoardStageZoomOut"),
        action("BoardStageResetZoom"), action("BoardStageFrameSelection"), nullptr, action("BoardStageRotateCW"),
        action("BoardStageRotateCCW"), action("BoardStageResetRotation"), action("BoardStageMirror"), action("BoardStageResetPan"),
        action("BoardStageResetView"), nullptr, action("BoardCollapseSide"), action("BoardCollapseBottom"), nullptr,
        action("BoardCameraGuide"), action("BoardCameraPreview")});
    connect(m_stage, &BoardStage::viewChanged, this, [this] { m_actions->setChecked(QStringLiteral("BoardStageMirror"), m_stage->mirrored()); });
}

void BoardWindow::collapseViews(QString const& region)
{
    bool const side = region == QLatin1String("side");
    QString const id = side ? QStringLiteral("BoardCollapseSide") : QStringLiteral("BoardCollapseBottom");
    CollapsedViews& collapsed = side ? m_collapsedSide : m_collapsedBottom;
    auto inRegion = [this, side](QDockWidget* dock) {
        if (dock->isFloating())
            return false;
        Qt::DockWidgetArea const area = dockWidgetArea(dock);
        return side ? (area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea)
                    : (area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea);
    };
    QAction* action = m_actions->action(id);
    if (action && action->isChecked()) {
        collapsed = {};
        CollapsedViews hiding;
        for (auto* dock : {m_thumbnailDock, m_layerDock, m_objectsDock, m_captionDock, m_timelineDock}) {
            if (!inRegion(dock) || dock->isHidden())
                continue;
            hiding.docks << dock;
            // Background tabs stay open, but only the front tab has a visible region.
            if (!dock->visibleRegion().isEmpty() && !tabifiedDockWidgets(dock).isEmpty())
                hiding.frontTabs << dock;
        }
        for (auto* dock : hiding.docks)
            dock->hide();
        collapsed = hiding;
        if (collapsed.docks.isEmpty())
            m_actions->setChecked(id, false);
    } else {
        CollapsedViews const showing = collapsed;
        collapsed = {};
        for (auto* dock : showing.docks)
            if (inRegion(dock))
                dock->show();
        auto const thumbnailTabs = tabifiedDockWidgets(m_thumbnailDock);
        bool thumbnailFrontRestored = false;
        for (auto* dock : showing.frontTabs) {
            if (!inRegion(dock) || dock->isHidden())
                continue;
            dock->raise();
            if (dock == m_thumbnailDock || thumbnailTabs.contains(dock))
                thumbnailFrontRestored = true;
        }
        if (!thumbnailFrontRestored && showing.docks.contains(m_thumbnailDock) && inRegion(m_thumbnailDock) && !m_thumbnailDock->isHidden())
            m_thumbnailDock->raise();
    }
}

void BoardWindow::clearCollapsed()
{
    m_collapsedSide = {};
    m_collapsedBottom = {};
    m_actions->setChecked(QStringLiteral("BoardCollapseSide"), false);
    m_actions->setChecked(QStringLiteral("BoardCollapseBottom"), false);
}

void BoardWindow::syncViewActions()
{
    for (auto const& entry : viewDocks)
        m_actions->setChecked(QLatin1String(entry.action), !dockFor(QLatin1String(entry.view))->isHidden());
}

void BoardWindow::showBoardView(QString const& view)
{
    revealView(view, true);
}

void BoardWindow::revealView(QString const& view, bool focus)
{
    auto reveal = [focus](QDockWidget* dock, QWidget* target) {
        dock->show();
        dock->raise();
        if (focus) {
            dock->window()->activateWindow();
            focusInside(target);
        }
    };
    if (view == QLatin1String("stage")) {
        m_stage->show();
        if (focus) {
            activateWindow();
            m_stage->focusCanvas();
        }
    } else if (view == QLatin1String("layers")) {
        reveal(m_layerDock, m_layers);
    } else if (view == QLatin1String("objects")) {
        reveal(m_objectsDock, m_objects);
    } else if (view == QLatin1String("timeline")) {
        reveal(m_timelineDock, m_timeline);
    } else if (view == QLatin1String("thumbnails")) {
        reveal(m_thumbnailDock, m_thumbnails);
    } else if (view == QLatin1String("inspector")) {
        // Reopening the container is not a request to switch its current page.
        reveal(m_captionDock, m_inspectorTabs->currentWidget());
    } else {
        QWidget* page = m_captions;
        if (view == QLatin1String("library"))
            page = m_library;
        else if (view == QLatin1String("storyboard"))
            page = m_outline;
        else if (view == QLatin1String("toolproperties"))
            page = m_toolProperties;
        m_inspectorTabs->setCurrentWidget(page);
        reveal(m_captionDock, page);
    }
}

void BoardWindow::toggleBoardView(QString const& view)
{
    for (auto const& entry : viewDocks) {
        if (view != QLatin1String(entry.view))
            continue;
        QAction* action = m_actions->action(QLatin1String(entry.action));
        QDockWidget* dock = dockFor(view);
        if (action && action->isChecked())
            revealView(view, false);
        else
            dock->close();
    }
}

void BoardWindow::populateToolbarMenu(QMenu* menu)
{
    menu->clear();
    QStringList customizable;
    for (QString const& id : m_actions->toolbarIds()) {
        if (auto* bar = findChild<QToolBar*>(id, Qt::FindDirectChildrenOnly)) {
            menu->addAction(bar->toggleViewAction());
            if (m_actions->toolbarCustomizable(id))
                customizable << id;
        }
    }
    if (customizable.isEmpty())
        return;
    menu->addSeparator();
    QMenu* customize = menu->addMenu(tr("Customize Toolbar"));
    for (QString const& id : customizable) {
        QAction* entry = customize->addAction(m_actions->toolbarText(id) + QStringLiteral("..."));
        entry->setObjectName(QStringLiteral("BoardCustomize.") + id);
        connect(entry, &QAction::triggered, this, [this, id] { m_actions->customizeToolbar(id, this); });
    }
}

void BoardWindow::stageView(QString const& command)
{
    m_stage->viewCommand(command);
}

void BoardWindow::mirrorStage(bool mirrored)
{
    m_stage->setMirrored(mirrored);
}

void BoardWindow::storeView()
{
    if (m_document.path().isEmpty())
        return;
    bool const previewing = m_workspacePreview && m_workspacePreview->projectPath == m_document.path();
    BoardView view = previewing ? m_workspacePreview->stageView : m_stage->view();
    if (!previewing || !m_document.panel(view.shot, view.panel)) {
        view.shot = std::max(0, m_selected.first);
        view.panel = std::max(0, m_selected.second);
    }
    m_document.setView(view);
}

void BoardWindow::restoreView()
{
    restoreWorkspacePreview(false);
    BoardView const view = m_document.project().view;
    selectPanel(view.shot, view.panel, false);
    m_actions->setChecked(QStringLiteral("BoardStageMirror"), view.mirror);
    QTimer::singleShot(0, this, [this, path = m_document.path(), view] {
        if (m_document.path() == path)
            m_stage->applyView(view);
    });
}
