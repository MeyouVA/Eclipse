#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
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

#include <algorithm>
#include <utility>

namespace {
bool isNormalWindow(QWidget const& window)
{
    return window.isWindow()
        && !(window.windowState() & (Qt::WindowMaximized | Qt::WindowMinimized | Qt::WindowFullScreen));
}
}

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
        buildCameraPoseButton();
        for (QString const& id : m_actions->toolbarIds()) {
            if (auto* toolbar = m_actions->createToolbar(id, this)) {
                toolbar->setIconSize(QSize(20, 20));
                addToolBar(id == QLatin1String("BoardDrawingToolbar") ? Qt::LeftToolBarArea : Qt::TopToolBarArea, toolbar);
                // The stock last toolbar has room without moving saved neighboring toolbars.
                if (id == QLatin1String("BoardTransportToolbar"))
                    buildWorkspaceToolbar(toolbar);
            }
        }
        m_actions->installShortcuts(this);
        m_stage->canvas()->setProjectSaveAction(m_actions->action(QStringLiteral("BoardSave")));
        buildViewMenus();
        m_captions->setFindAction(m_actions->action(QStringLiteral("BoardFindCaption")));
        m_captions->setSoundtrackActions({m_actions->action(QStringLiteral("BoardFirstFrame")),
            m_actions->action(QStringLiteral("BoardStop")), m_actions->action(QStringLiteral("BoardPlay")),
            m_actions->action(QStringLiteral("BoardLastFrame")), m_actions->action(QStringLiteral("BoardSoundImport")),
            m_actions->action(QStringLiteral("BoardSoundMute")), m_actions->action(QStringLiteral("BoardSoundRemove"))});
        if (auto* brush = m_actions->action(QStringLiteral("BoardBrush"))) {
            if (auto* tools = brush->actionGroup()) {
                connect(tools, &QActionGroup::triggered, this, [this](QAction* action) { m_stage->setToolLabel(action->iconText()); });
                if (auto* dropper = m_actions->action(QStringLiteral("BoardToolDropper"))) {
                    auto* const canvas = m_stage->canvas();
                    connect(canvas, &Canvas::toolChanged, this,
                        [this, tools, dropper, previous = QPointer<QAction>(brush), previousTool = int(canvas->tool())](int tool) mutable {
                            auto* const checked = tools->checkedAction();
                            if (!checked || tool == Canvas::Dropper)
                                return;
                            if (checked != dropper) {
                                previous = checked;
                                previousTool = tool;
                                return;
                            }
                            if (!previous || previousTool != tool)
                                return;
                            // Leaving the Camera Tool for Dropper leaves only its underlying Hand tool to return to.
                            auto* const restored = previous == m_actions->action(QStringLiteral("BoardCameraTool"))
                                ? m_actions->action(QStringLiteral("BoardHand")) : previous.data();
                            if (restored) {
                                restored->setChecked(true);
                                m_stage->setToolLabel(restored->iconText());
                                previous = restored;
                            }
                        });
                }
            }
        }
        m_actions->setChecked(QStringLiteral("BoardBrush"), true);
    } else {
        QMessageBox::warning(this, tr("Eclipse Storyboard"), error);
    }

    loadWorkspaceSettings();
    applyPreferences();
    connect(&m_document, &BoardDocument::projectChanged, this, &BoardWindow::updateProjectState);
    connect(&m_document, &BoardDocument::panelReviewStatusChanged, this, &BoardWindow::updateProjectState);
    connect(&m_document, &BoardDocument::panelReviewNoteChanged, this, &BoardWindow::updateProjectState);
    connect(&m_document, &BoardDocument::panelReviewCuesChanged, this, &BoardWindow::updateProjectState);
    connect(&m_document, &BoardDocument::panelCaptionBatchChanged, this, &BoardWindow::updateProjectState);
    connect(&m_document, &BoardDocument::panelCaptionBatchChanged, m_captions, &BoardCaptions::refreshCaptionText);
    connect(&m_document, &BoardDocument::projectChanged, this, &BoardWindow::refreshWorkspace);
    connect(m_document.undoStack(), &QUndoStack::cleanChanged, this, &BoardWindow::updateProjectState);
    QTimer::singleShot(0, this, &BoardWindow::offerPackRecovery);
    m_recoveryTimer = new QTimer(this);
    m_recoveryTimer->setObjectName(QStringLiteral("BoardRecoveryTimer"));
    m_recoveryTimer->setSingleShot(true);
    m_recoveryTimer->setInterval(60000);
    auto const scheduleRecovery = [this] {
        if (m_document.path().isEmpty() || m_document.undoStack()->isClean())
            m_recoveryTimer->stop();
        else if (!m_recoveryTimer->isActive())
            m_recoveryTimer->start();
    };
    connect(&m_document, &BoardDocument::projectChanged, m_recoveryTimer, scheduleRecovery);
    connect(&m_document, &BoardDocument::panelReviewStatusChanged, m_recoveryTimer, scheduleRecovery);
    connect(&m_document, &BoardDocument::panelReviewNoteChanged, m_recoveryTimer, scheduleRecovery);
    connect(&m_document, &BoardDocument::panelReviewCuesChanged, m_recoveryTimer, scheduleRecovery);
    connect(&m_document, &BoardDocument::panelCaptionBatchChanged, m_recoveryTimer, scheduleRecovery);
    connect(m_recoveryTimer, &QTimer::timeout, this, [this] {
        if (m_exportingPackedPictures || m_preparingEditableCut || m_cameraMoveShelfOpen || m_timingPassAuditionOpen) {
            if (!m_document.path().isEmpty() && !m_document.undoStack()->isClean())
                m_recoveryTimer->start();
            return;
        }
        QString error;
        if (!m_document.writeRecovery(&error)) {
            statusBar()->showMessage(error, 5000);
            m_recoveryTimer->start();
        }
    });
    updateProjectState();
}

void BoardWindow::updateNumberedVersionAction()
{
    if (auto* action = m_actions->action(QStringLiteral("BoardSaveVersion"))) {
        bool const allowed = canSaveNewVersion();
        action->setEnabled(allowed);
        action->setStatusTip(!allowed && !m_document.path().isEmpty() ? numberedVersionHint() : QString{});
    }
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
    for (auto const* id : {"BoardSave", "BoardSaveAs", "BoardPack", "BoardBackup",
                           "BoardClose", "BoardRefreshThumbnails", "BoardExtract", "BoardInsert", "BoardMerge"})
        enabled(id, loaded);
    enabled("BoardSettings", loaded);
    updateNumberedVersionAction();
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
    ProjectLeave leave;
    if (!confirmDiscard(leave) || !settlePack(&drop) || !saveWorkspaceSettings() || !validProjectLeave(leave)) {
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

void BoardWindow::fitRestoredWindow()
{
    if (!isVisible() || !isNormalWindow(*this))
        return;
    QRect const work = availableClientArea();
    if (!work.isValid())
        return;

    // Leave already usable clients alone, even if some window trim is clipped.
    QSize const minimum = minimumSize().expandedTo(minimumSizeHint());
    QRect const shown(geometry().topLeft(), size().expandedTo(minimum));
    if (shown.bottom() <= screen()->availableGeometry().bottom() || minimum.boundedTo(work.size()) != minimum)
        return;

    // Keep the restored size if a move alone is enough. Otherwise shrink only
    // the dimensions that cannot fit, then move as little as the work area allows.
    QSize const fitted = shown.size().boundedTo(work.size());
    int const x = std::clamp(shown.x(), work.left(), work.right() - fitted.width() + 1);
    int const y = std::clamp(shown.y(), work.top(), work.bottom() - fitted.height() + 1);
    setGeometry(x, y, fitted.width(), fitted.height());
}

void BoardWindow::showEvent(QShowEvent* event)
{
    if (auto* handle = windowHandle())
        connect(handle, &QWindow::screenChanged, this, &BoardWindow::updateCaptionHeaderForWorkArea, Qt::UniqueConnection);
    updateCaptionHeaderForWorkArea();
    auto const source = std::exchange(m_initialGeometry, InitialGeometry::Handled);
    if (isNormalWindow(*this)) {
        if (source == InitialGeometry::Default) {
            QRect const work = availableClientArea();
            QSize const fitted = size().boundedTo(work.size());
            if (work.isValid() && fitted != size())
                resize(fitted);
        } else if (source == InitialGeometry::Restored) {
            m_initialGeometry = InitialGeometry::AwaitingPaint;
        }
    }
    QMainWindow::showEvent(event);
    sizeDefaultLayoutSoon();
}

void BoardWindow::paintEvent(QPaintEvent* event)
{
    QMainWindow::paintEvent(event);
    if (m_initialGeometry == InitialGeometry::AwaitingPaint) {
        m_initialGeometry = InitialGeometry::Handled;
        // Restored dock tabs and the status bar may not have their final size
        // hints at showEvent. Fit once after their first layout and paint.
        QTimer::singleShot(0, this, &BoardWindow::fitRestoredWindow);
    }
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

void BoardWindow::undo()
{
    if (m_document.nextHistoryChangesCameraMove(false)) {
        if (auto const blocked = cameraMoveEditorBlock(); !blocked.isEmpty()) {
            statusBar()->showMessage(blocked, 5500);
            return;
        }
    }
    if (m_document.nextHistoryReplacesPanelArtwork(false)) {
        if (QString const blocked = panelTrayEditBlock(true); !blocked.isEmpty()) {
            statusBar()->showMessage(blocked, 5500);
            return;
        }
    }
    if (m_document.nextHistoryChangesCaptionBatch(false)) {
        if (QString const blocked = captionBatchEditBlock(); !blocked.isEmpty()) {
            statusBar()->showMessage(blocked, 5500);
            return;
        }
    }
    m_document.undoStack()->undo();
}

void BoardWindow::redo()
{
    if (m_document.nextHistoryChangesCameraMove(true)) {
        if (auto const blocked = cameraMoveEditorBlock(); !blocked.isEmpty()) {
            statusBar()->showMessage(blocked, 5500);
            return;
        }
    }
    if (m_document.nextHistoryReplacesPanelArtwork(true)) {
        if (QString const blocked = panelTrayEditBlock(true); !blocked.isEmpty()) {
            statusBar()->showMessage(blocked, 5500);
            return;
        }
    }
    if (m_document.nextHistoryChangesCaptionBatch(true)) {
        if (QString const blocked = captionBatchEditBlock(); !blocked.isEmpty()) {
            statusBar()->showMessage(blocked, 5500);
            return;
        }
    }
    m_document.undoStack()->redo();
}
