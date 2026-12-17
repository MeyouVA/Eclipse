#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardTimeline.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/AppSettings.h"

#include <QDockWidget>
#include <QLayout>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>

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
    restoreGeometry(prefs.value(QStringLiteral("geometry")).toByteArray());
    QString const last = prefs.value(QStringLiteral("active")).toString();
    if (workspaceIds.contains(last))
        m_workspace = last;
    loadWorkspace();
}

void BoardWindow::saveWorkspaceSettings()
{
    QSettings prefs = settings();
    prefs.beginGroup(QStringLiteral("board/workspace"));
    prefs.setValue(QStringLiteral("geometry"), saveGeometry());
    prefs.setValue(QStringLiteral("active"), m_workspace);
    QByteArray const state = saveState(layoutVersion);
    prefs.setValue(workspaceKey(m_workspace) + QStringLiteral("/layout"), state);
    prefs.setValue(workspaceKey(m_workspace) + QStringLiteral("/inspector"), m_inspectorTabs->currentIndex());
    if (m_workspace == QLatin1String("horizontal"))
        prefs.setValue(QStringLiteral("layout"), state);
}

void BoardWindow::switchWorkspace(QString const& name)
{
    if (m_workspace == name || !workspaceIds.contains(name))
        return;
    saveWorkspaceSettings();
    m_workspace = name;
    loadWorkspace();
    settings().setValue(QStringLiteral("board/workspace/active"), name);
}

void BoardWindow::loadWorkspace()
{
    applyWorkspacePreset();
    QSettings prefs = settings();
    prefs.beginGroup(QStringLiteral("board/workspace"));
    auto const fallback = m_workspace == QLatin1String("horizontal") ? prefs.value(QStringLiteral("layout")) : QVariant();
    auto const state = prefs.value(workspaceKey(m_workspace) + QStringLiteral("/layout"), fallback).toByteArray();
    if (restoreState(state, layoutVersion)) {
        m_sizeDefaultOnMaximize = false;
        int const tab = prefs.value(workspaceKey(m_workspace) + QStringLiteral("/inspector"), m_inspectorTabs->currentIndex()).toInt();
        m_inspectorTabs->setCurrentIndex(std::clamp(tab, 0, m_inspectorTabs->count() - 1));
    }
    syncViewActions();
}

void BoardWindow::restoreDefaultLayout()
{
    if (m_workspace != QLatin1String("horizontal"))
        saveWorkspaceSettings();
    m_workspace = QStringLiteral("horizontal");
    applyWorkspacePreset();
    saveWorkspaceSettings();
}

void BoardWindow::applyWorkspacePreset()
{
    bool const overview = m_workspace == QLatin1String("overview");
    clearCollapsed();
    restoreState(m_defaultLayout, layoutVersion);
    m_thumbnails->setOverview(overview);
    m_timeline->setOverviewRail(false);
    m_captions->setCompactHeader(m_workspace == QLatin1String("timeline"));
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
    } else if (m_workspace == QLatin1String("timeline")) {
        revealView(QStringLiteral("timeline"), false);
    }
    sizeReferenceLayout();
    m_sizeDefaultOnMaximize = !isMaximized();
    for (auto const& id : workspaceIds)
        m_actions->setChecked(QStringLiteral("workspace.") + id, id == m_workspace);
    syncViewActions();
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
