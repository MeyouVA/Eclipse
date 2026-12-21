#include "board/ui/BoardWindow.h"
#include "board/ui/BoardDockTitle.h"
#include "board/ui/BoardLayers.h"
#include "board/ui/BoardLibrary.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardTimeline.h"
#include "board/ui/BoardCaptions.h"
#include "canvas/ObjectsPanel.h"
#include "actions/manager/ActionManager.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QHash>
#include <QKeyEvent>
#include <QListView>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QScrollBar>
#include <QSet>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace {
bool canLocateTimeline(BoardTimeline const& timeline)
{
    auto const* viewport = timeline.viewport();
    return timeline.length() > 0 && viewport->isVisible() && !viewport->visibleRegion().isEmpty();
}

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

    void watchTimelinePanFocus(QDockWidget& dock, QScrollBar& rail)
    {
        connect(&dock, &QDockWidget::visibilityChanged, this, [this, source = &dock, pan = QPointer<QScrollBar>(&rail)](bool exposed) {
            if (exposed || !pan || !pan->hasFocus())
                return;
            auto const from = placement(*source);
            // A pointer tab switch can park the old focused widget instead of changing focus.
            QTimer::singleShot(0, this, [this, from, pan] {
                if (!pan || !pan->hasFocus() || !pan->visibleRegion().isEmpty())
                    return;
                if (QApplication::activeWindow() == m_window && !QApplication::activePopupWidget()
                    && !QApplication::activeModalWidget() && !from.floating && samePlacement(from)) {
                    for (auto* tabs : m_window->findChildren<QTabBar*>(QString(), Qt::FindDirectChildrenOnly)) {
                        if (!tabs->isEnabled() || tabs->visibleRegion().isEmpty())
                            continue;
                        auto const group = liveGroup(*tabs);
                        auto const* front = group.value(tabs->currentIndex());
                        if (group.contains(from.dock) && front && front != from.dock && isFront(*front)) {
                            tabs->setFocus(Qt::TabFocusReason);
                            return;
                        }
                    }
                }
                pan->clearFocus();
            });
        });
    }

    void watchTimelineOptions(QToolButton& button)
    {
        m_timelineOptions = &button;
        button.installEventFilter(this);
    }

    void watchTitle(QDockWidget& dock, BoardDockTitle& title)
    {
        auto* const menu = title.menu();
        connect(menu, &QMenu::aboutToShow, this, [this, target = &dock, menu] {
            // The title bar rebuilds its view-specific commands first.
            for (QAction* const action : menu->actions())
                if (action->objectName() == QLatin1String("BoardDockCloseView")) {
                    addMoveGroups(*menu, *target, action);
                    break;
                }
        });
        connect(&title, &BoardDockTitle::keyboardDocked, this, [this, target = &dock] {
            // Let the floating menu and Qt's window change unwind before
            // returning keyboard navigation to the dock's remembered group.
            auto const returned = placement(*target);
            QTimer::singleShot(0, this, [this, returned] { focusReturnedDock(returned); });
        });
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && m_timelineOptions && watched == m_timelineOptions.data()
            && m_timelineOptions->hasFocus() && m_timelineOptions->isEnabled() && !m_timelineOptions->visibleRegion().isEmpty()
            && !QApplication::activePopupWidget() && !QApplication::activeModalWidget()) {
            auto const* key = static_cast<QKeyEvent const*>(event);
            if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
                // Let Space open the focused timeline options before a project shortcut can use it.
                event->accept();
                return true;
            }
        }
        if (watched == m_window) {
            if (event->type() == QEvent::ChildAdded || event->type() == QEvent::Show)
                watchBarsSoon();
            return false;
        }
        auto* const tabs = qobject_cast<QTabBar*>(watched);
        if (!tabs || tabs->parentWidget() != m_window || !tabs->isVisible())
            return false;
        if (event->type() == QEvent::ShortcutOverride && tabs->hasFocus() && !QApplication::activePopupWidget()) {
            auto const* key = static_cast<QKeyEvent const*>(event);
            if ((key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)
                && (key->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier && !liveGroup(*tabs).isEmpty()) {
                // Keep native dock navigation local, even when an arrow reaches the end of the group.
                event->accept();
                return true;
            }
        }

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

    struct Placement {
        QPointer<QDockWidget> dock;
        QList<QPointer<QDockWidget>> peers;
        Qt::DockWidgetArea area = Qt::NoDockWidgetArea;
        bool floating = false;
    };

    Placement placement(QDockWidget& dock) const
    {
        Placement result{&dock, {}, m_window->dockWidgetArea(&dock), dock.isFloating()};
        for (auto* peer : m_window->tabifiedDockWidgets(&dock))
            result.peers << peer;
        return result;
    }

    bool samePlacement(Placement const& saved) const
    {
        if (!saved.dock || saved.dock->parentWidget() != m_window || saved.floating != saved.dock->isFloating()
            || saved.area != m_window->dockWidgetArea(saved.dock))
            return false;
        auto const peers = m_window->tabifiedDockWidgets(saved.dock);
        return peers.size() == saved.peers.size() && std::all_of(saved.peers.cbegin(), saved.peers.cend(),
            [&peers](QPointer<QDockWidget> const& peer) { return peer && peers.contains(peer); });
    }

    void focusReturnedDock(Placement const& returned)
    {
        if (returned.floating || returned.area == Qt::NoDockWidgetArea
            || !samePlacement(returned) || !returned.dock->isVisible())
            return;
        auto* const dock = returned.dock.data();
        auto* const active = QApplication::activeWindow();
        if ((active && active != m_window && active != dock)
            || QApplication::activeModalWidget() || QApplication::activePopupWidget())
            return;

        dock->raise();
        m_window->activateWindow();
        for (auto* tabs : m_window->findChildren<QTabBar*>(QString(), Qt::FindDirectChildrenOnly)) {
            if (liveGroup(*tabs).value(tabs->currentIndex()) == dock) {
                tabs->setFocus(Qt::TabFocusReason);
                return;
            }
        }
        if (auto* const title = qobject_cast<BoardDockTitle*>(dock->titleBarWidget());
            title && title->menuButton()->isVisible() && title->menuButton()->isEnabled())
            title->menuButton()->setFocus(Qt::TabFocusReason);
    }

    bool canMove(QDockWidget& source) const
    {
        return m_docks.contains(&source) && source.parentWidget() == m_window && source.isVisible()
            && source.features().testFlag(QDockWidget::DockWidgetMovable)
            && (source.isFloating() || m_window->dockWidgetArea(&source) != Qt::NoDockWidgetArea);
    }

    static bool isFront(QDockWidget const& dock)
    {
        return dock.isVisible() && !dock.isFloating() && !dock.visibleRegion().isEmpty();
    }

    bool canReceive(QDockWidget& source, QDockWidget& target) const
    {
        auto const area = m_window->dockWidgetArea(&target);
        return &source != &target && target.parentWidget() == m_window && isFront(target)
            && area != Qt::NoDockWidgetArea && source.allowedAreas().testFlag(area)
            && !m_window->tabifiedDockWidgets(&target).contains(&source);
    }

    static QString areaName(Qt::DockWidgetArea area)
    {
        switch (area) {
        case Qt::LeftDockWidgetArea: return BoardWindow::tr("Left");
        case Qt::RightDockWidgetArea: return BoardWindow::tr("Right");
        case Qt::TopDockWidgetArea: return BoardWindow::tr("Top");
        case Qt::BottomDockWidgetArea: return BoardWindow::tr("Bottom");
        default: return {};
        }
    }

    void moveTab(QDockWidget& source, QDockWidget& destination, QPointer<QWidget> const& formerFocus)
    {
        QList<QPointer<QDockWidget>> fronts;
        for (auto const& dock : m_docks)
            if (dock && dock != &source && isFront(*dock))
                fronts << dock;
        // Qt only groups a floating dock's live widget after it has redocked.
        if (source.isFloating())
            source.setFloating(false);
        QPointer<QDockWidget> previous;
        for (auto* peer : m_window->tabifiedDockWidgets(&source))
            if (fronts.contains(peer)) {
                previous = peer;
                break;
            }
        m_window->tabifyDockWidget(&destination, &source);
        if (previous && !previous->isHidden() && !m_window->tabifiedDockWidgets(&source).contains(previous))
            previous->raise();
        source.raise();
        m_window->activateWindow();
        if (formerFocus && formerFocus->isVisible() && formerFocus->isEnabled()) {
            formerFocus->setFocus(Qt::OtherFocusReason);
        } else if (auto* const content = source.widget()) {
            auto* const pages = qobject_cast<QTabWidget*>(content);
            if (auto* const active = pages ? pages->currentWidget() : content)
                focusInside(active);
        }
    }

    void addMoveGroups(QMenu& menu, QDockWidget& source, QAction* before)
    {
        if (!canMove(source))
            return;
        QList<Placement> destinations;
        QSet<QDockWidget*> found;
        for (auto const& dock : m_docks) {
            if (!dock || found.contains(dock) || !canReceive(source, *dock))
                continue;
            auto const group = placement(*dock);
            if (std::any_of(group.peers.cbegin(), group.peers.cend(),
                            [this](QPointer<QDockWidget> const& peer) { return !m_docks.contains(peer); }))
                continue;
            found.insert(dock);
            for (auto const& peer : group.peers)
                found.insert(peer);
            destinations << group;
        }
        if (destinations.isEmpty())
            return;
        std::stable_sort(destinations.begin(), destinations.end(),
                         [](Placement const& a, Placement const& b) { return a.area < b.area; });

        // Options is persistent; reuse just this one submenu across rebuilds.
        auto const id = QStringLiteral("BoardMoveTabGroupMenu");
        auto* choices = menu.findChild<QMenu*>(id, Qt::FindDirectChildrenOnly);
        if (!choices) {
            choices = new QMenu(BoardWindow::tr("Move to Tab Group"), &menu);
            choices->setObjectName(id);
        }
        choices->clear();
        menu.insertMenu(before, choices)->setObjectName(QStringLiteral("BoardMoveTabGroup"));

        auto labelFor = [](Placement const& p) { return BoardWindow::tr("%1 (%2)").arg(p.dock->windowTitle(), areaName(p.area)); };
        QHash<QString, int> duplicateLabels;
        for (auto const& destination : std::as_const(destinations))
            ++duplicateLabels[labelFor(destination)];
        int ordinal = 0;
        Placement const from = placement(source);
        QWidget* const focus = QApplication::focusWidget();
        QPointer<QWidget> const formerFocus = source.widget() && source.widget()->isAncestorOf(focus) ? focus : nullptr;
        for (auto const& destination : std::as_const(destinations)) {
            ++ordinal;
            QString label = labelFor(destination);
            if (duplicateLabels.value(label) > 1)
                label = BoardWindow::tr("%1, group %2").arg(label).arg(ordinal);
            if (from.floating) {
                QStringList peers;
                for (auto const& peer : destination.peers)
                    if (peer && !peer->isHidden() && !peer->isFloating())
                        peers << peer->windowTitle();
                if (!peers.isEmpty())
                    label = BoardWindow::tr("%1, with %2").arg(label, peers.join(QStringLiteral(", ")));
            }
            QAction* const choice = choices->addAction(label.replace(u'&', QStringLiteral("&&")));
            choice->setObjectName(QStringLiteral("BoardMoveTarget_") + destination.dock->objectName());
            connect(choice, &QAction::triggered, this, [this, from, destination, formerFocus] {
                // Let the popup unwind before changing or retiring its native tab bar.
                QTimer::singleShot(0, this, [this, from, destination, formerFocus] {
                    if (samePlacement(from) && samePlacement(destination) && canMove(*from.dock) && canReceive(*from.dock, *destination.dock))
                        moveTab(*from.dock, *destination.dock, formerFocus);
                });
            });
        }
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
        addMoveGroups(*menu, *dock, close);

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
    QPointer<QToolButton> m_timelineOptions;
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
    for (auto const* id : {"BoardRemovePanel", "BoardRemoveScene"})
        m_library->guardProjectRemovalShortcut(m_actions->action(QLatin1String(id)));

    auto addActions = [this](QMenu* menu, std::initializer_list<char const*> ids) {
        for (auto const* id : ids) {
            if (!id)
                menu->addSeparator();
            else if (auto* action = m_actions->action(QLatin1String(id)))
                menu->addAction(action);
        }
    };
    m_thumbnailDock->setTitleBarWidget(new BoardDockTitle(m_thumbnailDock, [addActions](QMenu* menu) {
        addActions(menu, {"BoardNewPanel", "BoardNewScene", "BoardDuplicatePanel",
                          "BoardMovePanelEarlier", "BoardMovePanelLater", "BoardRemovePanel", nullptr, "BoardRefreshThumbnails"});
    }));
    m_layerDock->setTitleBarWidget(new BoardDockTitle(m_layerDock, [this](QMenu* menu) { m_layers->populateMenu(menu); }));
    m_objectsDock->setTitleBarWidget(new BoardDockTitle(m_objectsDock, [this](QMenu* menu) { m_objects->populateMenu(menu); }));
    m_captionDock->setTitleBarWidget(new BoardDockTitle(m_captionDock, [this, addActions](QMenu* menu) {
        QPointer<BoardDockTitle> const title = qobject_cast<BoardDockTitle*>(m_captionDock->titleBarWidget());
        for (int i = 0; i < m_inspectorTabs->count(); ++i) {
            QAction* tab = menu->addAction(m_inspectorTabs->tabText(i));
            tab->setCheckable(true);
            tab->setChecked(i == m_inspectorTabs->currentIndex());
            connect(tab, &QAction::triggered, m_inspectorTabs, [tabs = m_inspectorTabs, title, i] {
                if (tabs->currentIndex() == i)
                    return;
                tabs->setCurrentIndex(i);
                if (!title || !title->confirmingWithKeyboard())
                    return;
                QPointer<QWidget> const page = tabs->currentWidget();
                QPointer<QWidget> const host = tabs->window();
                QPointer<QToolButton> const button = title->menuButton();
                // Focus the chosen page only after the native popup releases its focus.
                QTimer::singleShot(0, tabs, [tabs, page, host, button] {
                    if (!page || tabs->currentWidget() != page || page->visibleRegion().isEmpty()
                        || !host || tabs->window() != host || QApplication::activeWindow() != host
                        || !button || QApplication::focusWidget() != button
                        || QApplication::activePopupWidget() || QApplication::activeModalWidget())
                        return;
                    focusInside(page);
                });
            });
        }
        menu->addSeparator();
        addActions(menu, {"BoardCaptionAdd", "BoardCaptionRemove", "BoardFindCaption"});
    }));
    auto* const locateTimeline = m_actions->action(QStringLiteral("BoardLocateTimelinePlayhead"));
    auto const syncLocate = [this, locateTimeline] {
        if (locateTimeline)
            locateTimeline->setEnabled(canLocateTimeline(*m_timeline));
    };
    if (locateTimeline) {
        syncLocate();
        for (auto* heading : menuBar()->actions()) {
            auto* const menu = heading->menu();
            if (menu && menu->actions().contains(locateTimeline)) {
                connect(menu, &QMenu::aboutToShow, locateTimeline, syncLocate);
                break;
            }
        }
    }
    m_timelineDock->setTitleBarWidget(new BoardDockTitle(m_timelineDock, [this, addActions, syncLocate](QMenu* menu) {
        addActions(menu, {"BoardTimelineZoomIn", "BoardTimelineZoomOut"});
        if (m_timelineDock->isFloating()) {
            syncLocate();
            addActions(menu, {"BoardLocateTimelinePlayhead", "BoardGoToFrame", "BoardGoToScene"});
            auto const addSoundtrackReveal = [this, menu](QString const& text, void (BoardTimeline::*revealFrame)()) {
                auto* const reveal = menu->addAction(text, this, [this, revealFrame] {
                    if (m_timelineDock->isFloating() && !m_playback->playing() && canLocateTimeline(*m_timeline))
                        (m_timeline->*revealFrame)();
                });
                auto const update = [reveal](bool playing) { reveal->setEnabled(!playing); };
                update(m_playback->playing());
                connect(m_playback, &BoardPlayback::playingChanged, reveal, update);
                return reveal;
            };
            if (m_timeline->canRevealSoundtrackStart())
                addSoundtrackReveal(tr("Reveal Soundtrack Start"), &BoardTimeline::revealSoundtrackStart);
            if (m_timeline->canRevealSoundtrackEnd())
                addSoundtrackReveal(tr("Reveal Soundtrack End"), &BoardTimeline::revealSoundtrackEnd)
                    ->setToolTip(tr("Scroll to the last soundtrack frame within the storyboard without moving the playhead."));
        }
        addActions(menu, {nullptr, "BoardPanelDuration", "BoardSoundImport"});
    }));
    buildPanelTrayControls();
    buildPanelComparisonControls();
    buildCutBoundaryControl();
    auto* const tabs = new BoardDockTabContext(this, {m_thumbnailDock, m_layerDock, m_objectsDock, m_captionDock, m_timelineDock});
    tabs->watchTimelinePanFocus(*m_timelineDock, *m_timeline->horizontalScrollBar());
    if (auto* const title = qobject_cast<BoardDockTitle*>(m_timelineDock->titleBarWidget()))
        tabs->watchTimelineOptions(*title->menuButton());
    for (auto const& entry : viewDocks) {
        QDockWidget* dock = dockFor(QLatin1String(entry.view));
        if (auto* title = qobject_cast<BoardDockTitle*>(dock->titleBarWidget()))
            tabs->watchTitle(*dock, *title);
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
    auto action = [this](char const* id) { return m_actions->action(QLatin1String(id)); };
    m_stage->setViewActions({action("BoardFitStage"), action("BoardCameraGuide"), action("BoardCameraPreview"),
        action("BoardStageZoomOut"), action("BoardStageZoomIn"), action("BoardStageRotateCCW"), action("BoardStageRotateCW"),
        action("BoardStageMirror")});
    m_stage->setViewMenuActions({action("BoardFitStage"), action("BoardStageZoomIn"), action("BoardStageZoomOut"),
        action("BoardStageResetZoom"), action("BoardStageFrameSelection"), nullptr, action("BoardStageRotateCW"),
        action("BoardStageRotateCCW"), action("BoardStageResetRotation"), action("BoardStageMirror"), action("BoardStageResetPan"),
        action("BoardStageResetView")}, {action("BoardCollapseSide"), action("BoardCollapseBottom"),
        nullptr, action("BoardCameraGuide"), action("BoardCameraPreview")});
    connect(m_stage, &BoardStage::viewChanged, this, [this] { m_actions->setChecked(QStringLiteral("BoardStageMirror"), m_stage->mirrored()); });
}

bool BoardWindow::dockInRegion(QDockWidget* dock, bool side) const
{
    if (dock->isFloating())
        return false;
    Qt::DockWidgetArea const area = dockWidgetArea(dock);
    return side ? (area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea)
                : (area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea);
}

void BoardWindow::collapseViews(QString const& region)
{
    bool const side = region == QLatin1String("side");
    QString const id = side ? QStringLiteral("BoardCollapseSide") : QStringLiteral("BoardCollapseBottom");
    CollapsedViews& collapsed = side ? m_collapsedSide : m_collapsedBottom;

    QAction* action = m_actions->action(id);
    if (action && action->isChecked()) {
        collapsed = {};
        CollapsedViews hiding;
        for (auto* dock : {m_thumbnailDock, m_layerDock, m_objectsDock, m_captionDock, m_timelineDock}) {
            if (!dockInRegion(dock, side) || dock->isHidden())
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
            if (dockInRegion(dock, side))
                dock->show();
        auto const thumbnailTabs = tabifiedDockWidgets(m_thumbnailDock);
        bool thumbnailFrontRestored = false;
        for (auto* dock : showing.frontTabs) {
            if (!dockInRegion(dock, side) || dock->isHidden())
                continue;
            dock->raise();
            if (dock == m_thumbnailDock || thumbnailTabs.contains(dock))
                thumbnailFrontRestored = true;
        }
        if (!thumbnailFrontRestored && showing.docks.contains(m_thumbnailDock) && dockInRegion(m_thumbnailDock, side) && !m_thumbnailDock->isHidden())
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
    if (view == QLatin1String("timeline-playhead")) {
        if (canLocateTimeline(*m_timeline))
            m_timeline->revealCurrentFrame();
        return;
    }
    revealView(view, true);
}

bool BoardWindow::canHideOverviewStage() const
{
    return m_workspace == QLatin1String("overview") && !m_workspacePreview && m_stage->isVisible();
}

void BoardWindow::hideOverviewStage()
{
    if (!canHideOverviewStage())
        return;
    auto const* const previous = QApplication::focusWidget();
    bool const wasInStage = previous == m_stage || m_stage->isAncestorOf(previous);
    m_stage->hide();

    // Hiding the focused Stage can give native focus to a parked tab.
    // Reuse the exposed sibling's focus without showing or raising anything.
    auto const* const current = QApplication::focusWidget();
    if (!wasInStage || !current || current->window() != this || QApplication::activeWindow() != this
        || QApplication::activePopupWidget() || QApplication::activeModalWidget())
        return;
    for (auto const& entry : viewDocks) {
        auto* const dock = dockFor(QLatin1String(entry.view));
        if (dock->isFloating() || dock->isHidden() || !dock->visibleRegion().isEmpty()
            || (current != dock && !dock->isAncestorOf(current)))
            continue;
        for (auto* const peer : tabifiedDockWidgets(dock)) {
            if (peer->isFloating() || !peer->isVisible() || peer->visibleRegion().isEmpty())
                continue;
            auto* target = peer->widget();
            if (auto* const pages = qobject_cast<QTabWidget*>(target))
                target = pages->currentWidget();
            if (target && target->isEnabled() && !target->visibleRegion().isEmpty())
                focusInside(target);
            break;
        }
        break;
    }
}

bool BoardWindow::focusNextPrevChild(bool next)
{
    auto const* focus = QApplication::focusWidget();
    // A pointer tab switch can leave keyboard focus inside the parked Library.
    // Enter the already visible Layers list rather than continuing through that hidden group.
    if (next && focus && m_library && m_inspectorTabs->currentWidget() == m_library && m_library->isAncestorOf(focus)
        && QApplication::activeWindow() == this && !QApplication::activePopupWidget() && !QApplication::activeModalWidget()
        && m_captionDock->isVisible() && !m_captionDock->isFloating() && m_captionDock->visibleRegion().isEmpty()
        && m_layerDock->isVisible() && !m_layerDock->isFloating() && !m_layerDock->visibleRegion().isEmpty()
        && tabifiedDockWidgets(m_captionDock).contains(m_layerDock) && m_layers->focusListForTab())
        return true;
    return QMainWindow::focusNextPrevChild(next);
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
            bool const stopped = !m_playback->playing();
            if (stopped && m_cameraPreview) {
                // Go to Stage resumes editing. Keep that choice when the next frame is shown.
                m_cameraPreview = false;
                m_actions->setChecked(QStringLiteral("BoardCameraPreview"), false);
            }
            m_stage->focusView(stopped);
        }
    } else if (view == QLatin1String("layers")) {
        reveal(m_layerDock, m_layers);
    } else if (view == QLatin1String("objects")) {
        reveal(m_objectsDock, m_objects);
    } else if (view == QLatin1String("timeline")) {
        reveal(m_timelineDock, m_timeline);
    } else if (view == QLatin1String("thumbnails")) {
        reveal(m_thumbnailDock, m_thumbnails);
        if (focus) {
            m_browsingThumbnailsDuringReview = false;
            QModelIndex const current = m_thumbnails->currentIndex();
            if (current.isValid() && m_thumbnails->selectionModel()->isSelected(current)
                && m_thumbnails->panelAddress(current) == m_selected
                && !m_thumbnails->viewport()->rect().intersects(m_thumbnails->visualRect(current))) {
                // The explicit Show command locates the selected card, without reselection.
                bool const strip = m_thumbnails->flow() == QListView::LeftToRight && !m_thumbnails->isWrapping();
                auto* const cross = strip ? m_thumbnails->verticalScrollBar() : m_thumbnails->horizontalScrollBar();
                int const pan = cross->value();
                m_thumbnails->scrollTo(current);
                cross->setValue(pan);
            }
        }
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
        if (focus && page == m_outline) {
            m_browsingOutlineDuringReview = false;
            QModelIndex const current = m_outline->currentIndex();
            QRect const row = m_outline->visualRect(current);
            if (current.isValid() && m_outline->selectionModel()->isSelected(current)
                && m_thumbnails->panelAddress(current) == m_selected
                && (row.isEmpty() || row.bottom() < 0 || row.top() >= m_outline->viewport()->height())) {
                // Reveal the current panel vertically without changing an intentional horizontal pan.
                auto* const horizontal = m_outline->horizontalScrollBar();
                int const pan = horizontal->value();
                m_outline->scrollTo(current);
                horizontal->setValue(pan);
            }
        }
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

BoardView BoardWindow::viewForSave() const
{
    bool const previewing = m_workspacePreview && m_workspacePreview->projectPath == m_document.path();
    BoardView view = previewing ? m_workspacePreview->stageView : m_stage->view();
    if (!previewing || !m_document.panel(view.shot, view.panel)) {
        view.shot = std::max(0, m_selected.first);
        view.panel = std::max(0, m_selected.second);
    }
    return view;
}

void BoardWindow::storeView()
{
    if (!m_document.path().isEmpty())
        m_document.setView(viewForSave());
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
