#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCaptions.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/AppSettings.h"
#include "launcher/WelcomeDialog.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTimer>

bool BoardWindow::openProject(QString const& path)
{
    return openProject(path, nullptr);
}

bool BoardWindow::openProject(QString const& path, bool* viewed)
{
    if (viewed)
        *viewed = false;
    if (auto const result = viewUnwritableProject(path)) {
        if (viewed)
            *viewed = *result;
        return *result;
    }
    BoardPackCache::Entry drop;
    if (!confirmDiscard() || !settlePack(&drop) || !loadProject(path))
        return false;
    dropPackCache(drop);
    return true;
}

bool BoardWindow::loadProject(QString const& path)
{
    QString error;
    if (BoardPackCache::isPack(path)) {
        if (!loadPack(path))
            return false;
    } else if (!m_document.open(path, &error) && !restoreMissingArtwork(path, error)) {
        QMessageBox::warning(this, tr("Eclipse Storyboard"),
                             tr("Could not open %1:\n%2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    rememberProjectPath();
    restoreView();
    if (m_document.hasRecovery() || m_document.isLegacyProject()) {
        QTimer::singleShot(0, this, [this, path = m_document.path()] {
            if (m_document.path() != path)
                return;
            if (m_document.hasRecovery())
                offerProjectRecovery(path);
            else
                offerLegacyConversion(path);
        });
    }
    return true;
}

void BoardWindow::convertLegacyProject()
{
    QString const path = m_document.path();
    offerLegacyConversion(path);
}

void BoardWindow::offerLegacyConversion(QString const& path)
{
    if (m_document.path() != path || !m_document.isLegacyProject())
        return;
    QMessageBox prompt(QMessageBox::Question, tr("Convert Legacy Board"),
        tr("This board uses the older single-file layout. Convert it in its current folder? "
           "Eclipse will update the .ecb file in place and store its artwork in that folder."),
        QMessageBox::NoButton, this);
    prompt.setObjectName(QStringLiteral("BoardLegacyConversion"));
    auto* convert = prompt.addButton(tr("Convert Project"), QMessageBox::AcceptRole);
    auto* open = prompt.addButton(tr("Open Original"), QMessageBox::RejectRole);
    prompt.setDefaultButton(open);
    prompt.setEscapeButton(open);
    prompt.exec();
    if (prompt.clickedButton() == convert && m_document.path() == path && m_document.isLegacyProject() && saveChanges())
        statusBar()->showMessage(tr("Project converted in its current folder."), 5000);
}

void BoardWindow::rememberProjectPath()
{
    QString const absolute = m_document.packPath().isEmpty() ? m_document.path() : m_document.packPath();
    setWindowFilePath(absolute);
    QSettings prefs = settings();
    QStringList recent = prefs.value(QStringLiteral("board/recentProjects")).toStringList();
    recent.removeIf([&absolute](QString const& item) { return item.compare(absolute, Qt::CaseInsensitive) == 0; });
    recent.prepend(absolute);
    while (recent.size() > 12)
        recent.removeLast();
    prefs.setValue(QStringLiteral("board/recentProjects"), recent);
}

bool BoardWindow::saveChanges()
{
    QString error;
    storeView();
    if (!m_document.save(&error)) {
        QMessageBox::warning(this, tr("Eclipse Storyboard"), error);
        return false;
    }
    updateProjectState();
    statusBar()->showMessage(tr("Project saved."), 2500);
    return true;
}

void BoardWindow::saveProject()
{
    m_captions->commitFocusedPanelEdit();
    saveChanges();
}

void BoardWindow::closeProject()
{
    BoardPackCache::Entry drop;
    if (m_document.path().isEmpty() || !confirmDiscard() || !settlePack(&drop))
        return;
    showCameraPreview(false);
    m_actions->setChecked(QStringLiteral("BoardCameraPreview"), false);
    m_document.close();
    dropPackCache(drop);
    setWindowFilePath(QString());
}

bool BoardWindow::confirmDiscard()
{
    bool const clean = m_document.undoStack()->isClean();
    auto const draft = clean ? m_captions->pendingPanelEdit() : std::nullopt;
    if (clean && !draft)
        return true;

    bool stale = false;
    QObject confirmation;
    std::optional<QSignalBlocker> pauseEditor;
    if (draft) {
        // Moving focus into the question must not accept the edit before the answer.
        pauseEditor.emplace(draft->editor);
        connect(&m_document, &BoardDocument::projectChanged, &confirmation, [&stale] { stale = true; });
    }
    auto const choice = QMessageBox::warning(this, tr("Eclipse Storyboard"), tr("Save changes to the current project?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    pauseEditor.reset();
    if (draft) {
        if (stale)
            return false;
        if (choice == QMessageBox::Save) {
            bool const accepted = draft->frames ? m_document.setPanelLength(draft->shot, draft->panel, *draft->frames)
                : m_document.setPanelName(draft->shot, draft->panel, draft->text);
            return accepted && saveChanges();
        }
        if (choice == QMessageBox::Discard) {
            m_captions->discardPanelEdit(*draft);
            return true;
        }
        m_captions->resumePanelEdit(*draft);
        return false;
    }
    return choice == QMessageBox::Discard || (choice == QMessageBox::Save && saveChanges());
}

void BoardWindow::showWelcome()
{
    WelcomeDialog welcome(ActionManager::defaultDirectory(), WelcomeDialog::Mode::Storyboard, this);
    if (welcome.exec() == QDialog::Accepted)
        openProject(welcome.path());
}

void BoardWindow::chooseProject()
{
    QString const directory = windowFilePath().isEmpty()
        ? settings().value(QStringLiteral("board/welcome/directory")).toString()
        : QFileInfo(windowFilePath()).absolutePath();
    QString const path = QFileDialog::getOpenFileName(this, tr("Open Project"), directory, tr("Eclipse Storyboard (*.ecb *.ecbz)"));
    if (!path.isEmpty())
        openProject(path);
}

void BoardWindow::showRecent(QMenu* menu)
{
    menu->clear();
    auto const recent = settings().value(QStringLiteral("board/recentProjects")).toStringList();
    for (QString const& path : recent) {
        QFileInfo const info(path);
        if (info.isFile()) {
            auto* action = menu->addAction(info.completeBaseName().replace(QLatin1String("&"), QLatin1String("&&")));
            action->setToolTip(QDir::toNativeSeparators(path));
            connect(action, &QAction::triggered, this, [this, path] { openProject(path); });
        }
    }
    if (menu->isEmpty())
        menu->addAction(tr("No recent projects"))->setEnabled(false);
    menu->addSeparator();
    auto* clear = menu->addAction(tr("Clear Recent Projects"));
    clear->setEnabled(!recent.isEmpty());
    connect(clear, &QAction::triggered, this, [] { settings().remove(QStringLiteral("board/recentProjects")); });
}
