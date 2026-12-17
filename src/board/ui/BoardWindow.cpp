#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardStage.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/AppSettings.h"

#include <QAction>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QScreen>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QWindow>
#include <QActionGroup>

BoardWindow::BoardWindow(QWidget* parent) : QMainWindow(parent), m_actions(new ActionManager(this))
{
    setObjectName(QStringLiteral("BoardWindow"));
    setProperty("boardDark", settings().value(QStringLiteral("prefs/darkStyle"), true).toBool());
    setWindowTitle(tr("Eclipse Storyboard"));
    resize(1200, 760);
    buildWorkspace();

    QString const resources = ActionManager::defaultDirectory();
    QFile workspaceStyle(QDir(resources).filePath(QStringLiteral("board/workspace.qss")));
    if (workspaceStyle.open(QIODevice::ReadOnly))
        setStyleSheet(QString::fromUtf8(workspaceStyle.readAll()));
    m_actions->setSettingsGroup(QStringLiteral("board"));
    m_actions->setIconDirectory(resources);
    m_actions->registerResponder(QStringLiteral("window"), this);
    QString error;
    if (m_actions->load(QDir(resources).filePath(QStringLiteral("board")), &error)) {
        m_actions->populateMenuBar(QStringLiteral("menu.main"), menuBar());
        for (QString const& id : m_actions->toolbarIds()) {
            if (auto* toolbar = m_actions->createToolbar(id, this)) {
                toolbar->setIconSize(QSize(20, 20));
                addToolBar(id == QLatin1String("BoardDrawingToolbar") ? Qt::LeftToolBarArea : Qt::TopToolBarArea, toolbar);
            }
        }
        m_actions->installShortcuts(this);
        buildViewMenus();
        m_captions->setFindAction(m_actions->action(QStringLiteral("BoardFindCaption")));
        m_captions->setSoundtrackActions({m_actions->action(QStringLiteral("BoardFirstFrame")),
            m_actions->action(QStringLiteral("BoardStop")), m_actions->action(QStringLiteral("BoardPlay")),
            m_actions->action(QStringLiteral("BoardLastFrame")), m_actions->action(QStringLiteral("BoardSoundImport")),
            m_actions->action(QStringLiteral("BoardSoundMute")), m_actions->action(QStringLiteral("BoardSoundRemove"))});
        if (auto* brush = m_actions->action(QStringLiteral("BoardBrush"))) {
            if (auto* tools = brush->actionGroup())
                connect(tools, &QActionGroup::triggered, this, [this](QAction* action) { m_stage->setToolLabel(action->iconText()); });
        }
        m_actions->setChecked(QStringLiteral("BoardBrush"), true);
    } else {
        QMessageBox::warning(this, tr("Eclipse Storyboard"), error);
    }

    loadWorkspaceSettings();
    applyPreferences();
    connect(&m_document, &BoardDocument::projectChanged, this, &BoardWindow::updateProjectState);
    connect(&m_document, &BoardDocument::projectChanged, this, &BoardWindow::refreshWorkspace);
    connect(m_document.undoStack(), &QUndoStack::cleanChanged, this, &BoardWindow::updateProjectState);
    QTimer::singleShot(0, this, &BoardWindow::offerPackRecovery);
    m_recoveryTimer = new QTimer(this);
    m_recoveryTimer->setObjectName(QStringLiteral("BoardRecoveryTimer"));
    m_recoveryTimer->setSingleShot(true);
    m_recoveryTimer->setInterval(60000);
    connect(&m_document, &BoardDocument::projectChanged, m_recoveryTimer, [this] {
        if (m_document.path().isEmpty() || m_document.undoStack()->isClean())
            m_recoveryTimer->stop();
        else if (!m_recoveryTimer->isActive())
            m_recoveryTimer->start();
    });
    connect(m_recoveryTimer, &QTimer::timeout, this, [this] {
        QString error;
        if (!m_document.writeRecovery(&error)) {
            statusBar()->showMessage(error, 5000);
            m_recoveryTimer->start();
        }
    });
    updateProjectState();
}

void BoardWindow::updateProjectState()
{
    if (m_workspacePreview && m_workspacePreview->projectPath != m_document.path())
        restoreWorkspacePreview(false);
    bool const loaded = !m_document.path().isEmpty();
    auto* history = m_document.undoStack();
    auto enabled = [this](char const* id, bool on) {
        if (auto* action = m_actions->action(QLatin1String(id)))
            action->setEnabled(on);
    };
    for (auto const* id : {"BoardSave", "BoardSaveAs", "BoardSaveVersion", "BoardPack", "BoardBackup",
                           "BoardClose", "BoardRefreshThumbnails", "BoardExtract", "BoardInsert", "BoardMerge"})
        enabled(id, loaded);
    enabled("BoardSettings", loaded);
    enabled("BoardSaveVersion", loaded && m_document.packPath().isEmpty());
    enabled("BoardConvertLegacy", m_document.isLegacyProject());
    enabled("BoardCleanArtwork", loaded && !m_document.isLegacyProject() && m_document.packPath().isEmpty());
    enabled("BoardRestoreAssets", loaded && !m_document.isLegacyProject() && m_document.packPath().isEmpty());
    enabled("BoardUndo", history->canUndo());
    enabled("BoardRedo", history->canRedo());
    updatePanelActions();
    setWindowModified(!history->isClean());
    if (loaded) {
        auto const& project = m_document.project();
        qsizetype panels = 0;
        for (auto const& shot : project.shots)
            panels += shot.panels.size();
        QString title = project.title.isEmpty() ? project.name : project.title;
        QString const base = QFileInfo(m_document.packPath().isEmpty() ? m_document.path() : m_document.packPath()).completeBaseName();
        if (base != project.name)
            title = tr("%1 (%2)").arg(title, base);
        if (!m_document.packPath().isEmpty())
            title = tr("%1 [packed]").arg(title);
        setWindowTitle(tr("%1[*] — Eclipse Storyboard").arg(title));
        if (!project.sound.asset.isEmpty() && !QFileInfo(project.audioPath(m_document.path())).isFile()) {
            statusBar()->showMessage(tr("Sound file missing for “%1”. Use Sound > Relink Sound to locate a replacement.").arg(project.sound.name));
            return;
        }
        statusBar()->showMessage(tr("Scenes: %1  |  Panels: %2  |  %3 × %4  |  %5 fps")
            .arg(project.shots.size()).arg(panels).arg(project.width).arg(project.height).arg(project.fps));
    } else {
        setWindowTitle(tr("Eclipse Storyboard"));
        statusBar()->clearMessage();
    }
}

void BoardWindow::closeEvent(QCloseEvent* event)
{
    BoardPackCache::Entry drop;
    if (!confirmDiscard() || !settlePack(&drop) || !saveWorkspaceSettings()) {
        event->ignore();
        return;
    }
    m_document.close();
    dropPackCache(drop);
    QMainWindow::closeEvent(event);
}

QRect BoardWindow::availableClientArea() const
{
    auto const* handle = windowHandle();
    auto const* target = handle ? handle->screen() : nullptr;
    return target && isWindow() ? target->availableGeometry().marginsRemoved(handle->frameMargins()) : QRect();
}

void BoardWindow::showEvent(QShowEvent* event)
{
    if (auto* handle = windowHandle())
        connect(handle, &QWindow::screenChanged, this, &BoardWindow::updateCaptionHeaderForWorkArea, Qt::UniqueConnection);
    updateCaptionHeaderForWorkArea();
    if (m_fitInitialWindow) {
        m_fitInitialWindow = false;
        if (isWindow() && !(windowState() & (Qt::WindowMaximized | Qt::WindowMinimized | Qt::WindowFullScreen))) {
            // Use real frame margins on first show. Never resize a restored window.
            QRect const work = availableClientArea();
            QSize const fitted = size().boundedTo(work.size());
            if (work.isValid() && fitted != size())
                resize(fitted);
        }
    }
    QMainWindow::showEvent(event);
    sizeDefaultLayoutSoon();
}

void BoardWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    sizeDefaultLayoutSoon();
}

void BoardWindow::sizeDefaultLayoutSoon()
{
    if (!m_sizeDefaultOnMaximize)
        return;
    QTimer::singleShot(0, this, [this, previewing = m_workspacePreview.has_value()] {
        if (!m_sizeDefaultOnMaximize || previewing != m_workspacePreview.has_value())
            return;
        sizeReferenceLayout();
        // Done once the window really has its maximized size; until then the next resize sizes it again.
        if (isMaximized() && screen() && width() >= screen()->availableGeometry().width() - 32)
            m_sizeDefaultOnMaximize = false;
    });
}

void BoardWindow::undo() { m_document.undoStack()->undo(); }
void BoardWindow::redo() { m_document.undoStack()->redo(); }
