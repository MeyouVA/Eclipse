#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardTimeline.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/AppSettings.h"

#include <QAction>
#include <QDockWidget>
#include <QLayout>
#include <QScreen>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>

namespace {
constexpr int layoutVersion = 1;
QStringList const workspaceIds{QStringLiteral("horizontal"), QStringLiteral("overview"), QStringLiteral("vertical"),
                               QStringLiteral("drawing"), QStringLiteral("timeline")};

QString workspaceKey(QString const& name) { return QStringLiteral("presets/") + name; }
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
        if (restoreWorkspacePreview())
            statusBar()->showMessage(tr("Your workspace layout is restored."), 4000);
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
    applyWorkspacePreset();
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
