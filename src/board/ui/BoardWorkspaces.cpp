#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardTimeline.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/AppSettings.h"

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QFontMetrics>
#include <QLayout>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QScopeGuard>
#include <QScreen>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

namespace {
constexpr int layoutVersion = 1;
QStringList const workspaceIds{QStringLiteral("horizontal"), QStringLiteral("overview"), QStringLiteral("vertical"),
                               QStringLiteral("drawing"), QStringLiteral("timeline")};

QString workspaceKey(QString const& name) { return QStringLiteral("presets/") + name; }

QToolButton* overflowButton(QToolBar* toolbar)
{
    if (!toolbar)
        return nullptr;
    // The native overflow button is the one direct button not supplied by
    // a toolbar action. Leave it alone if that is ambiguous.
    auto buttons = toolbar->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly);
    for (auto* action : toolbar->actions())
        buttons.removeAll(qobject_cast<QToolButton*>(toolbar->widgetForAction(action)));
    return buttons.size() == 1 ? buttons.front() : nullptr;
}
}

void BoardWindow::buildWorkspaceToolbar(QToolBar* toolbar)
{
    auto* const workspace = new QMenu(tr("Workspace"), toolbar);
    workspace->setObjectName(QStringLiteral("BoardWorkspaceMenu"));
    if (auto* horizontal = m_actions->action(QStringLiteral("workspace.horizontal")))
        workspace->setIcon(horizontal->icon());
    auto add = [this](QMenu* menu, std::initializer_list<char const*> commands) {
        for (auto const* id : commands) {
            if (!id)
                menu->addSeparator();
            else if (auto* action = m_actions->action(QLatin1String(id)))
                menu->addAction(action);
        }
    };
    add(workspace, {"BoardPreviewPresetDefaults", nullptr, "workspace.overview", "workspace.horizontal",
                    "workspace.vertical", "workspace.drawing", "workspace.timeline", nullptr});
    auto* const panels = workspace->addMenu(tr("Panels"));
    panels->setObjectName(QStringLiteral("BoardWorkspacePanelsMenu"));
    add(panels, {"BoardViewThumbnails", "BoardViewLayers", "BoardViewObjects", "BoardViewInspector",
                 "BoardViewTimeline", nullptr});
    auto addFold = [this, panels](char const* id, char const* restoreId, QString const& text, QString const& emptyText, bool side) {
        auto* const collapse = m_actions->action(QLatin1String(id));
        if (!collapse)
            return;
        panels->addAction(collapse);
        auto* const restore = panels->addAction(text);
        restore->setObjectName(QLatin1String(restoreId));
        restore->setVisible(false);
        auto* const unavailable = panels->addAction(emptyText);
        unavailable->setEnabled(false);
        unavailable->setVisible(false);

        auto const* region = side ? &m_collapsedSide : &m_collapsedBottom;
        auto folded = [collapse, region] { return collapse->isChecked() && !region->docks.isEmpty(); };
        connect(panels, &QMenu::aboutToShow, restore, [this, panels, collapse, restore, unavailable, folded, region, side, text] {
            bool const showRestore = folded();
            bool hasOpenDock = false;
            if (!showRestore) {
                for (auto* dock : {m_thumbnailDock, m_layerDock, m_objectsDock, m_captionDock, m_timelineDock}) {
                    if (!dock->isHidden() && dockInRegion(dock, side)) {
                        hasOpenDock = true;
                        break;
                    }
                }
            }
            // Change only this menu's row; the Windows and Stage action
            // retains its existing enabled, checked, and shortcut behavior.
            if (!hasOpenDock)
                panels->removeAction(collapse);
            else if (!panels->actions().contains(collapse))
                panels->insertAction(restore, collapse);
            QStringList names;
            if (showRestore)
                for (auto* dock : region->docks)
                    if (dockInRegion(dock, side))
                        names << dock->windowTitle();
            QString label = text;
            if (!names.isEmpty()) {
                QString const members = QLocale().createSeparatedList(names).replace(u'&', QStringLiteral("&&"));
                label = tr("%1: %2").arg(text, members);
            }
            if (restore->text() != label)
                restore->setText(label);
            restore->setVisible(showRestore);
            restore->setEnabled(collapse->isEnabled());
            unavailable->setVisible(!showRestore && !hasOpenDock);
        });
        connect(restore, &QAction::triggered, collapse, [collapse, folded] {
            if (folded() && collapse->isEnabled())
                collapse->trigger();
        });
    };
    addFold("BoardCollapseSide", "BoardWorkspaceRestoreSidePanels", tr("Restore Side Panels"),
            tr("No open side panels to collapse"), true);
    addFold("BoardCollapseBottom", "BoardWorkspaceRestoreBottomPanels", tr("Restore Bottom Panels"),
            tr("No open bottom panels to collapse"), false);
    add(panels, {"BoardStageFocus"});
    if (auto* const goToStage = m_actions->action(QStringLiteral("BoardStageFocus"))) {
        auto* const hideStage = new QAction(tr("Hide Stage"), this);
        hideStage->setObjectName(QStringLiteral("BoardHideOverviewStage"));
        hideStage->setVisible(false);
        connect(hideStage, &QAction::triggered, this, &BoardWindow::hideOverviewStage);
        auto const updateHideStage = [this, hideStage] { hideStage->setVisible(canHideOverviewStage()); };
        panels->addAction(hideStage);
        connect(panels, &QMenu::aboutToShow, hideStage, updateHideStage);
        for (auto* heading : menuBar()->actions()) {
            auto* const menu = heading->menu();
            if (!menu)
                continue;
            auto const items = menu->actions();
            auto const index = items.indexOf(goToStage);
            if (index < 0)
                continue;
            menu->insertAction(items.value(index + 1), hideStage);
            connect(menu, &QMenu::aboutToShow, hideStage, updateHideStage);
            break;
        }
    }
    add(panels, {nullptr, "BoardCaptionsShow", "BoardStoryboardShow", "BoardLibraryShow", "BoardToolPropertiesShow"});

    // Bringing a panel forward is separate from toggling its visibility.
    auto* const focus = workspace->addMenu(tr("Focus Panel"));
    add(focus, {"BoardThumbnailsShow", "BoardLayersShow", "BoardObjectsShow"});
    auto* const inspector = focus->addAction(tr("Show Inspector (current page)"));
    inspector->setObjectName(QStringLiteral("BoardWorkspaceInspectorShow"));
    connect(inspector, &QAction::triggered, this, [this] { showBoardView(QStringLiteral("inspector")); });
    add(focus, {"BoardTimelineShow"});

    // A native action participates in toolbar overflow. Keep it after the
    // customizable commands, whose relative order and settings are unchanged.
    toolbar->addAction(workspace->menuAction());
    auto* const button = qobject_cast<QToolButton*>(toolbar->widgetForAction(workspace->menuAction()));
    if (!button)
        return;
    button->setObjectName(QStringLiteral("BoardWorkspaceButton"));
    button->setPopupMode(QToolButton::InstantPopup);
    button->setFocusPolicy(Qt::TabFocus);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->ensurePolished();
    if (auto* const overflow = overflowButton(toolbar)) {
        overflow->setProperty("workspaceOverflow", true);
        overflow->setToolButtonStyle(Qt::ToolButtonTextOnly);
        overflow->setText(QString(QChar(0x2026)));
        overflow->setFocusPolicy(Qt::TabFocus);
    }

    // A preview or preset switch must not rearrange neighboring toolbars.
    auto const metrics = button->fontMetrics();
    int width = button->sizeHint().width();
    int const chrome = width - metrics.horizontalAdvance(button->text());
    for (auto const& id : workspaceIds) {
        if (auto* a = m_actions->action(QStringLiteral("workspace.") + id)) {
            width = qMax(width, chrome + metrics.horizontalAdvance(tr("Workspace: %1").arg(a->iconText())));
            width = qMax(width, chrome + metrics.horizontalAdvance(tr("Preset Preview: %1").arg(a->iconText())));
        }
    }
    auto arrange = [button, width](Qt::Orientation orientation) {
        if (orientation == Qt::Horizontal) {
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setFixedWidth(width);
        } else {
            button->setMinimumWidth(0);
            button->setMaximumWidth(QWIDGETSIZE_MAX);
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        }
    };
    connect(toolbar, &QToolBar::orientationChanged, button, arrange);
    arrange(toolbar->orientation());
    updateWorkspaceButton();
}

void BoardWindow::updateWorkspaceButton()
{
    auto* button = findChild<QToolButton*>(QStringLiteral("BoardWorkspaceButton"));
    auto* const preset = m_actions->action(QStringLiteral("workspace.") + m_workspace);
    if (!button || !preset)
        return;
    bool const preview = m_workspacePreview.has_value();
    QString const text = (preview ? tr("Preset Preview: %1") : tr("Workspace: %1")).arg(preset->iconText());
    QString const help = preview ? tr("Previewing %1 defaults. To return, choose Windows > Workspace > Restore My Layout.").arg(preset->iconText())
                                 : tr("Switch presets, preview defaults, or show panels");
    button->defaultAction()->setText(text);
    button->defaultAction()->setToolTip(help);
    button->setAccessibleName(text);
    button->setAccessibleDescription(help);
    auto markPreview = [](QToolButton* control, bool marked) {
        if (!control->property("presetPreview").isValid() || control->property("presetPreview").toBool() != marked) {
            control->setProperty("presetPreview", marked);
            control->style()->unpolish(control);
            control->style()->polish(control);
            control->update();
        }
    };
    markPreview(button, preview);
    if (auto* const views = findChild<QToolBar*>(QStringLiteral("BoardViewToolbar"), Qt::FindDirectChildrenOnly)) {
        if (auto* const current = qobject_cast<QToolButton*>(views->widgetForAction(preset))) {
            // The already checked preset is also a direct Restore while previewing.
            if (preview) {
                QString const name = tr("Restore My Layout (%1 preset preview)").arg(preset->iconText());
                current->setAccessibleName(name);
                current->setAccessibleDescription(tr("Return to your workspace without saving the preview"));
                current->setToolTip(name);
                markPreview(current, true);
            } else if (current->property("presetPreview").toBool()) {
                current->setAccessibleName({});
                current->setAccessibleDescription({});
                current->setToolTip(preset->toolTip());
                markPreview(current, false);
            }
        }
    }
    if (auto* const overflow = overflowButton(qobject_cast<QToolBar*>(button->parentWidget()))) {
        QString const title = preview ? tr("More Playback and Workspace controls (%1)").arg(text)
                                      : tr("More Playback and Workspace controls");
        overflow->setAccessibleName(title);
        overflow->setAccessibleDescription(preview ? help : QString());
        overflow->setToolTip(preview ? title + u'\n' + help : title);
        markPreview(overflow, preview);
    }
}

void BoardWindow::loadWorkspaceSettings()
{
    m_defaultLayout = saveState(layoutVersion);
    QSettings prefs = settings();
    prefs.beginGroup(QStringLiteral("board/workspace"));
    bool const restored = restoreGeometry(prefs.value(QStringLiteral("geometry")).toByteArray());
    m_initialGeometry = restored ? InitialGeometry::Restored : InitialGeometry::Default;
    QString const last = prefs.value(QStringLiteral("active")).toString();
    if (workspaceIds.contains(last))
        m_workspace = last;
    loadWorkspace(true);
}

bool BoardWindow::saveWorkspaceSettings()
{
    // Use the original bytes even if Qt clamps the restored window to the current screen.
    QByteArray const geometry = m_workspacePreview ? m_workspacePreview->geometry : saveGeometry();
    QByteArray const state = m_workspacePreview ? m_workspacePreview->layout : saveState(layoutVersion);
    int const inspector = m_workspacePreview ? m_workspacePreview->inspectorPage : m_inspectorTabs->currentIndex();
    CollapsedViews const side = m_workspacePreview ? m_workspacePreview->side : m_collapsedSide;
    CollapsedViews const bottom = m_workspacePreview ? m_workspacePreview->bottom : m_collapsedBottom;
    if (!restoreWorkspacePreview())
        return false;
    QSettings prefs = settings();
    prefs.beginGroup(QStringLiteral("board/workspace"));
    prefs.setValue(QStringLiteral("geometry"), geometry);
    prefs.setValue(QStringLiteral("active"), m_workspace);
    QString const preset = workspaceKey(m_workspace);
    prefs.setValue(preset + QStringLiteral("/layout"), state);
    prefs.setValue(preset + QStringLiteral("/inspector"), inspector);
    // Qt records which docks are hidden, but not whether they were closed or
    // temporarily folded. Keep that distinction beside the unchanged layout.
    auto saveCollapsed = [&](QString const& region, CollapsedViews const& folded) {
        QString const key = preset + QStringLiteral("/collapsed/") + region;
        if (folded.docks.isEmpty()) {
            prefs.remove(key);
            return;
        }
        auto names = [](QList<QDockWidget*> const& docks) {
            QStringList result;
            for (auto const* dock : docks)
                result << dock->objectName();
            return result;
        };
        prefs.setValue(key + QStringLiteral("/docks"), names(folded.docks));
        prefs.setValue(key + QStringLiteral("/frontTabs"), names(folded.frontTabs));
    };
    saveCollapsed(QStringLiteral("side"), side);
    saveCollapsed(QStringLiteral("bottom"), bottom);
    if (m_workspace == QLatin1String("horizontal"))
        prefs.setValue(QStringLiteral("layout"), state);
    return true;
}

void BoardWindow::switchWorkspace(QString const& name)
{
    if (!workspaceIds.contains(name))
        return;
    if (m_workspace == name) {
        restoreWorkspacePreview();
        return;
    }
    if (!saveWorkspaceSettings())
        return;
    m_workspace = name;
    loadWorkspace();
    settings().setValue(QStringLiteral("board/workspace/active"), name);
}

void BoardWindow::loadWorkspace(bool startingUp)
{
    QSettings prefs = settings();
    prefs.beginGroup(QStringLiteral("board/workspace"));
    auto const fallback = m_workspace == QLatin1String("horizontal") ? prefs.value(QStringLiteral("layout")) : QVariant();
    QString const preset = workspaceKey(m_workspace);
    QByteArray state = prefs.value(preset + QStringLiteral("/layout"), fallback).toByteArray();
    if (startingUp && !state.isEmpty()) {
        // Check the stream with Qt itself before it can touch the startup
        // docks. An empty layout uses placeholders for unfamiliar dock names.
        QMainWindow check;
        check.setAttribute(Qt::WA_DontShowOnScreen);
        check.setDockOptions(dockOptions());
        for (Qt::DockWidgetArea const area : {Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea,
                                             Qt::TopDockWidgetArea, Qt::BottomDockWidgetArea})
            check.setTabPosition(area, tabPosition(area));
        if (!check.restoreState(state, layoutVersion))
            state.clear();
    }
    // The new window already has the base docks. Don't queue a second restore
    // before moving those docks for Overview or installing a saved layout.
    bool const useFreshDocks = startingUp && (!state.isEmpty() || m_workspace == QLatin1String("overview"));
    applyWorkspacePreset(!useFreshDocks);
    QByteArray const initialPreset = startingUp && !state.isEmpty() ? saveState(layoutVersion) : QByteArray();
    int const initialInspector = m_inspectorTabs->currentIndex();
    bool const initialVertical = m_thumbnails->flow() == QListView::TopToBottom;
    if (!state.isEmpty() && restoreState(state, layoutVersion)) {
        m_sizeDefaultOnMaximize = false;
        int const tab = prefs.value(preset + QStringLiteral("/inspector"), m_inspectorTabs->currentIndex()).toInt();
        m_inspectorTabs->setCurrentIndex(std::clamp(tab, 0, m_inspectorTabs->count() - 1));

        auto restoreCollapsed = [&](QString const& region, bool side) {
            QString const key = preset + QStringLiteral("/collapsed/") + region;
            QStringList const names = prefs.value(key + QStringLiteral("/docks")).toStringList();
            QStringList const fronts = prefs.value(key + QStringLiteral("/frontTabs")).toStringList();
            CollapsedViews folded;
            for (auto* dock : {m_thumbnailDock, m_layerDock, m_objectsDock, m_captionDock, m_timelineDock}) {
                if (!dock->isHidden() || dock->isFloating() || !names.contains(dock->objectName()))
                    continue;
                Qt::DockWidgetArea const area = dockWidgetArea(dock);
                bool const inRegion = side ? area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea
                                           : area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea;
                if (!inRegion)
                    continue;
                folded.docks << dock;
                // Qt doesn't expose tab partners while the whole group is hidden.
                // Only a dock we will actually expand may be brought to the front.
                if (fronts.contains(dock->objectName()))
                    folded.frontTabs << dock;
            }
            return folded;
        };
        m_collapsedSide = restoreCollapsed(QStringLiteral("side"), true);
        m_collapsedBottom = restoreCollapsed(QStringLiteral("bottom"), false);
        m_actions->setChecked(QStringLiteral("BoardCollapseSide"), !m_collapsedSide.docks.isEmpty());
        m_actions->setChecked(QStringLiteral("BoardCollapseBottom"), !m_collapsedBottom.docks.isEmpty());
    } else if (!initialPreset.isEmpty()) {
        // A failed read can have touched individual docks. Return to the
        // already assembled preset without re-docking it after a restore.
        if (saveState(layoutVersion) != initialPreset)
            restoreState(initialPreset, layoutVersion);
        m_inspectorTabs->setCurrentIndex(initialInspector);
        if ((m_thumbnails->flow() == QListView::TopToBottom) != initialVertical)
            m_thumbnails->setVertical(initialVertical);
    }
    syncViewActions();
}

void BoardWindow::restoreDefaultLayout()
{
    bool const horizontal = m_workspace == QLatin1String("horizontal");
    if (horizontal ? !restoreWorkspacePreview() : !saveWorkspaceSettings())
        return;
    m_workspace = QStringLiteral("horizontal");
    applyWorkspacePreset();
    saveWorkspaceSettings();
}

void BoardWindow::toggleWorkspacePreview()
{
    if (m_workspacePreview) {
        auto* const canvas = m_stage->canvas();
        auto const panel = m_selected;
        QString const project = m_document.path();
        auto* const popup = QApplication::activePopupWidget();
        auto const* menu = qobject_cast<QMenu*>(popup);
        bool const ownMenu = !popup || (menu && menu->actions().contains(m_actions->action(QStringLiteral("BoardPreviewPresetDefaults"))));
        QPointer<QPlainTextEdit> editor;
        int layer = -1;
        int revision = -1;
        QList<QPointer<QDockWidget>> restoredFloats;
        if (ownMenu && QApplication::activeWindow() == this && !QApplication::activeModalWidget()
            && !m_playback->playing() && !m_workspacePreview->stageHidden && m_workspacePreview->projectPath == project) {
            auto* const current = canvas->textEntryEditor();
            if (current && current->hasFocus() && current->window() == this)
                layer = m_stage->textLayerForPanel(panel.first, panel.second);
            if (layer >= 0) {
                editor = current;
                revision = current->document()->revision();
                for (auto* dock : {m_thumbnailDock, m_layerDock, m_objectsDock, m_captionDock, m_timelineDock})
                    if (!dock->isFloating())
                        restoredFloats << dock;
            }
        }
        if (!restoreWorkspacePreview())
            return;
        statusBar()->showMessage(tr("Your workspace layout is restored."), 4000);
        restoredFloats.removeIf([](auto const& dock) { return !dock || !dock->isFloating(); });
        if (editor && !restoredFloats.isEmpty()) {
            // Only take focus back from a dock this restore just floated,
            // once the command's popup and Qt's activation have unwound.
            QTimer::singleShot(0, this, [this, editor, revision, project, panel, layer, restoredFloats] {
                auto* const active = qobject_cast<QDockWidget*>(QApplication::activeWindow());
                if (!active || active->parentWidget() != this || !active->isFloating() || !restoredFloats.contains(active)
                    || QApplication::activePopupWidget() || QApplication::activeModalWidget()
                    || m_workspacePreview || m_playback->playing() || m_document.path() != project || m_selected != panel
                    || !editor || editor != m_stage->canvas()->textEntryEditor() || !editor->isVisible() || !editor->isEnabled()
                    || editor->window() != this || editor->document()->revision() != revision
                    || m_stage->textLayerForPanel(panel.first, panel.second) != layer)
                    return;
                activateWindow();
                editor->setFocus(Qt::OtherFocusReason);
            });
        }
        return;
    }
    m_workspacePreview = WorkspacePreview{
        .layout = saveState(layoutVersion),
        .geometry = saveGeometry(),
        .projectPath = m_document.path(),
        .stageView = m_stage->view(),
        .timelineStyle = m_timeline->styleSheet(),
        .side = m_collapsedSide,
        .bottom = m_collapsedBottom,
        .timelineMinimum = m_timeline->minimumHeight(),
        .inspectorPage = m_inspectorTabs->currentIndex(),
        .stageHidden = m_stage->isHidden(),
        .thumbnailsVertical = m_thumbnails->flow() == QListView::TopToBottom,
        .sizeDefaultOnMaximize = m_sizeDefaultOnMaximize
    };
    if (m_workspace == QLatin1String("overview")) {
        // The base dock layout stacks panels that will sit side by side in
        // Overview. Apply the size constraint only to the completed layout.
        auto* const dockLayout = layout();
        auto const constraint = dockLayout->sizeConstraint();
        auto const restoreConstraint = qScopeGuard([dockLayout, constraint] {
            dockLayout->setSizeConstraint(constraint);
            dockLayout->activate();
        });
        dockLayout->setSizeConstraint(QLayout::SetNoConstraint);
        applyWorkspacePreset();
    } else {
        applyWorkspacePreset();
    }
    syncWorkspacePreviewAction();
    statusBar()->showMessage(tr("Previewing preset defaults. Windows > Workspace > Restore My Layout returns to your layout."), 9000);
}

bool BoardWindow::restoreWorkspacePreview(bool restoreStageView)
{
    if (!m_workspacePreview)
        return true;
    auto const& saved = *m_workspacePreview;
    if (!restoreState(saved.layout, layoutVersion)) {
        statusBar()->showMessage(tr("Could not restore your workspace layout. Your saved layout was not changed."), 6500);
        return false;
    }

    m_sizeDefaultOnMaximize = false;
    m_stage->setVisible(!saved.stageHidden);
    m_thumbnails->setVertical(saved.thumbnailsVertical);
    if (m_timeline->styleSheet() != saved.timelineStyle)
        m_timeline->setStyleSheet(saved.timelineStyle);
    m_timeline->setMinimumHeight(saved.timelineMinimum);
    m_inspectorTabs->setCurrentIndex(saved.inspectorPage);
    if (saveGeometry() != saved.geometry)
        restoreGeometry(saved.geometry);
    m_sizeDefaultOnMaximize = saved.sizeDefaultOnMaximize;
    m_collapsedSide = saved.side;
    m_collapsedBottom = saved.bottom;
    m_actions->setChecked(QStringLiteral("BoardCollapseSide"), !m_collapsedSide.docks.isEmpty());
    m_actions->setChecked(QStringLiteral("BoardCollapseBottom"), !m_collapsedBottom.docks.isEmpty());
    syncViewActions();
    if (restoreStageView && saved.projectPath == m_document.path()) {
        layout()->activate();
        m_stage->applyView(saved.stageView);
    }
    m_workspacePreview.reset();
    syncWorkspacePreviewAction();
    statusBar()->clearMessage();
    return true;
}

void BoardWindow::syncWorkspacePreviewAction()
{
    auto* action = m_actions->action(QStringLiteral("BoardPreviewPresetDefaults"));
    if (!action)
        return;
    action->setText(m_workspacePreview ? tr("&Restore My Layout") : tr("&Preview Preset Defaults"));
    action->setToolTip(m_workspacePreview ? tr("Return to your workspace without saving the preview")
                                          : tr("Try this workspace's defaults without saving a layout"));
    updateWorkspaceButton();
}

void BoardWindow::applyWorkspacePreset(bool resetDockLayout)
{
    bool const overview = m_workspace == QLatin1String("overview");
    bool const horizontal = m_workspace == QLatin1String("horizontal");
    bool const timeline = m_workspace == QLatin1String("timeline");
    bool const compactHeader = timeline || (horizontal && m_compactHorizontalHeader);
    // Apply a smaller header before the dock restore can expand the window to
    // fit the temporarily stacked labels.
    if (compactHeader)
        setCaptionHeaderCompact(true);
    clearCollapsed();
    if (resetDockLayout)
        restoreState(m_defaultLayout, layoutVersion);
    m_thumbnails->setOverview(overview);
    m_timeline->setOverviewRail(false);
    m_stage->show();
    revealView(QStringLiteral("captions"), false);
    revealView(QStringLiteral("thumbnails"), false);
    if (overview) {
        m_stage->hide();
        m_layerDock->hide();
        m_objectsDock->hide();
        removeDockWidget(m_captionDock);
        addDockWidget(Qt::RightDockWidgetArea, m_thumbnailDock);
        splitDockWidget(m_thumbnailDock, m_captionDock, Qt::Horizontal);
        m_captionDock->show();
        m_inspectorTabs->setCurrentIndex(1);
    } else if (m_workspace == QLatin1String("vertical")) {
        addDockWidget(Qt::LeftDockWidgetArea, m_thumbnailDock);
    } else if (m_workspace == QLatin1String("drawing")) {
        m_captionDock->hide();
    } else if (timeline) {
        revealView(QStringLiteral("timeline"), false);
    }
    if (!horizontal && !timeline)
        setCaptionHeaderCompact(false);
    sizeReferenceLayout();
    // A preset may still install saved docks after this call. Measure the
    // settled Horizontal arrangement, keeping a known compact header until then.
    if (horizontal && isVisible())
        QTimer::singleShot(0, this, &BoardWindow::updateCaptionHeaderForWorkArea);
    m_sizeDefaultOnMaximize = !isMaximized();
    for (auto const& id : workspaceIds)
        m_actions->setChecked(QStringLiteral("workspace.") + id, id == m_workspace);
    syncViewActions();
    updateWorkspaceButton();
}

void BoardWindow::setCaptionHeaderCompact(bool compact)
{
    if (m_captions->compactHeader() == compact)
        return;
    m_captions->setCompactHeader(compact);
    m_inspectorTabs->updateGeometry();
    m_captionDock->layout()->invalidate();
    m_captionDock->updateGeometry();
    layout()->invalidate();
}

void BoardWindow::updateCaptionHeaderForWorkArea()
{
    if (m_workspace != QLatin1String("horizontal") || m_captionDock->isHidden() || m_captionDock->isFloating())
        return;
    QRect const work = availableClientArea();
    if (!work.isValid())
        return;
    connect(screen(), &QScreen::availableGeometryChanged, this, &BoardWindow::updateCaptionHeaderForWorkArea, Qt::UniqueConnection);

    // Measure the usual stacked fields without applying their larger layout.
    // Reuse Timeline's side-by-side fields only if that usual layout cannot fit.
    bool const wasCompact = m_captions->compactHeader();
    setCaptionHeaderCompact(false);
    bool const compact = minimumSizeHint().height() > work.height();
    m_compactHorizontalHeader = compact;
    if (compact)
        setCaptionHeaderCompact(true);
    if (compact != wasCompact) {
        m_captions->layout()->activate();
        layout()->activate();
    }
}

void BoardWindow::sizeReferenceLayout()
{
    auto titleHeight = [](QDockWidget const* dock) {
        if (auto const* title = dock->titleBarWidget())
            return title->sizeHint().height();
        return dock->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, dock);
    };
    int const timelineTitle = titleHeight(m_timelineDock);
    int const dockTabHeight = m_inspectorTabs->tabBar()->sizeHint().height();
    if (m_workspace == QLatin1String("overview")) {
        resizeDocks({m_thumbnailDock, m_captionDock}, {width() * 69 / 100, width() * 31 / 100}, Qt::Horizontal);
        int const available = height() - m_stage->y() - statusBar()->sizeHint().height()
            - style()->pixelMetric(QStyle::PM_DockWidgetSeparatorExtent, nullptr, this);
        int const normalRail = m_thumbnails->minimumHeight() + timelineTitle + dockTabHeight;
        int const twoRows = m_thumbnails->minimumHeight() + m_thumbnails->gridSize().height()
            + titleHeight(m_thumbnailDock);
        bool const compact = available - normalRail < twoRows;
        m_timeline->setOverviewRail(compact);
        int const rail = compact ? m_timeline->minimumHeight() + timelineTitle : normalRail;
        resizeDocks({m_thumbnailDock, m_timelineDock}, {std::max(1, available - rail), rail}, Qt::Vertical);
        return;
    }
    int const percent = m_workspace == QLatin1String("vertical") || m_workspace == QLatin1String("timeline") ? 25 : 31;
    resizeDocks({m_layerDock, m_captionDock}, {width() * 18 / 100, width() * percent / 100}, Qt::Horizontal);
    if (m_workspace == QLatin1String("vertical"))
        resizeDocks({m_thumbnailDock}, {width() * 13 / 100}, Qt::Horizontal);
    else if (m_workspace == QLatin1String("timeline")) {
        // Apply the compact Inspector header's new minimum before sizing the split.
        m_captions->layout()->activate();
        m_inspectorTabs->updateGeometry();
        m_captionDock->updateGeometry();
        layout()->invalidate();
        layout()->activate();
        constexpr int timingContentHeight = 280;
        resizeDocks({m_timelineDock}, {std::max(height() * 32 / 100, timingContentHeight + timelineTitle + dockTabHeight)}, Qt::Vertical);
    } else
        resizeDocks({m_thumbnailDock}, {height() * 24 / 100}, Qt::Vertical);
}
