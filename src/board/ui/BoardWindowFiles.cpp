#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardStage.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/AppSettings.h"
#include "launcher/WelcomeDialog.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QStyleOptionMenuItem>
#include <QStatusBar>
#include <QTextDocument>
#include <QTimer>
#include <algorithm>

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
    ProjectLeave leave;
    if (!confirmDiscard(leave) || !settlePack(&drop) || !loadProject(path, &leave))
        return false;
    dropPackCache(drop);
    return true;
}

bool BoardWindow::loadProject(QString const& path, ProjectLeave const* leave)
{
    if (leave && !validProjectLeave(*leave))
        return false;
    QString error;
    if (BoardPackCache::isPack(path)) {
        if (!loadPack(path, leave))
            return false;
    } else if (!m_document.open(path, &error) && !restoreMissingArtwork(path, error, leave)) {
        if (!leave || validProjectLeave(*leave))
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
    auto const* canvas = m_stage->canvas();
    if (canvas->textEntryComposing()) {
        statusBar()->showMessage(tr("Finish composing the Stage text, then save the project."), 4500);
        return;
    }
    if (canvas->hasTextEntryDraft()) {
        auto const draft = m_captions->pendingPanelEdit();
        std::optional<QSignalBlocker> pauseEditor;
        if (draft)
            pauseEditor.emplace(draft->editor);

        // Accept text while its original scratch scene and layer are still bound.
        // Committing focused Inspector metadata first can rebuild that scratch scene.
        if (!m_stage->commitTextForPanel(m_selected.first, m_selected.second)) {
            statusBar()->showMessage(tr("The original Stage text could not be saved safely. The project was not saved."), 4500);
            return;
        }
        pauseEditor.reset();
        if (draft)
            m_captions->resumePanelEdit(*draft);
    }
    m_captions->commitFocusedPanelEdit();
    saveChanges();
}

void BoardWindow::closeProject()
{
    BoardPackCache::Entry drop;
    ProjectLeave leave;
    if (m_document.path().isEmpty() || !confirmDiscard(leave) || !settlePack(&drop) || !validProjectLeave(leave))
        return;
    showCameraPreview(false);
    m_actions->setChecked(QStringLiteral("BoardCameraPreview"), false);
    m_document.close();
    dropPackCache(drop);
    setWindowFilePath(QString());
}

bool BoardWindow::ProjectLeave::matches(QPlainTextEdit const* current) const
{
    return current ? current == editor && current->document()->revision() == revision : revision < 0;
}

bool BoardWindow::validProjectLeave(ProjectLeave const& leave)
{
    if (leave.matches(m_stage->canvas()->textEntryEditor()))
        return true;
    statusBar()->showMessage(tr("The Stage text changed before leaving. The project is still open."), 4500);
    return false;
}

bool BoardWindow::confirmDiscard(ProjectLeave& leave)
{
    auto* const canvas = m_stage->canvas();
    QPointer<QPlainTextEdit> const editor = canvas->textEntryEditor();
    int const revision = editor ? editor->document()->revision() : -1;
    bool const stageDraft = canvas->hasTextEntryDraft();
    bool const clean = m_document.undoStack()->isClean();
    auto const draft = clean || stageDraft ? m_captions->pendingPanelEdit() : std::nullopt;

    auto readyToLeave = [this, canvas, &leave] {
        leave.editor = canvas->textEntryEditor();
        if (leave.editor) {
            leave.revision = leave.editor->document()->revision();
            // Even after Discard, keep the editor if a later chooser, save
            // or load fails. Cancel it only when replacement really begins.
            connect(&m_document, &BoardDocument::projectAboutToReset, &leave.scope, [canvas, &leave] {
                if (leave.matches(canvas->textEntryEditor()))
                    canvas->discardTextEntry();
            });
        }
        return true;
    };
    if (clean && !draft && !stageDraft)
        return readyToLeave();

    auto const selected = m_selected;
    auto const path = m_document.path();
    auto const pack = m_document.packPath();
    QPointer<QWidget> const focus = QApplication::focusWidget() ? QApplication::focusWidget() : focusWidget();
    auto restoreFocus = [&focus] {
        if (focus && focus->isVisible() && focus->isEnabled())
            focus->setFocus(Qt::OtherFocusReason);
    };
    bool stale = false;
    QObject confirmation;
    std::optional<QSignalBlocker> pauseEditor;
    if (draft) {
        // The dialog and the Stage commit must not implicitly accept the Inspector draft.
        pauseEditor.emplace(draft->editor);
    }
    QMetaObject::Connection watch;
    if (draft || stageDraft)
        watch = connect(&m_document, &BoardDocument::projectChanged, &confirmation, [&stale] { stale = true; });
    auto const choice = QMessageBox::warning(this, tr("Eclipse Storyboard"), tr("Save changes to the current project?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    disconnect(watch);

    if (stale || path != m_document.path() || pack != m_document.packPath()
        || (stageDraft && selected != m_selected) || canvas->textEntryEditor() != editor
        || (revision >= 0 && (!editor || editor->document()->revision() != revision))
        || (stageDraft && draft && !m_captions->matchesPendingPanelEdit(*draft))) {
        pauseEditor.reset();
        if (stageDraft || editor || canvas->textEntryActive()) {
            restoreFocus();
            statusBar()->showMessage(tr("A draft changed while the question was open. The project is still open."), 4500);
        }
        return false;
    }

    auto resumeEditing = [&] {
        pauseEditor.reset();
        if (draft)
            m_captions->resumePanelEdit(*draft);
        else if (stageDraft)
            restoreFocus();
    };
    if (choice != QMessageBox::Save && choice != QMessageBox::Discard) {
        resumeEditing();
        return false;
    }
    if (choice == QMessageBox::Save && stageDraft
        && !m_stage->commitTextForPanel(selected.first, selected.second)) {
        resumeEditing();
        statusBar()->showMessage(tr("The original Stage text could not be saved safely. The project is still open."), 4500);
        return false;
    }

    pauseEditor.reset();
    if (choice == QMessageBox::Discard) {
        if (draft)
            m_captions->discardPanelEdit(*draft);
        return readyToLeave();
    }
    if (draft) {
        bool const accepted = draft->frames ? m_document.setPanelLength(draft->shot, draft->panel, *draft->frames)
            : m_document.setPanelName(draft->shot, draft->panel, draft->text);
        if (!accepted)
            return false;
    }
    return saveChanges() && readyToLeave();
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

namespace {
QString distinguishingFolder(QString folder, QStringList otherFolders)
{
    constexpr QLatin1Char delimiter('/');
    // A folder name shared by every candidate adds width but no identity.
    for (qsizetype split = folder.lastIndexOf(delimiter); split > 0; split = folder.lastIndexOf(delimiter)) {
        QString const common = folder.sliced(split);
        if (!std::ranges::all_of(otherFolders, [&common](QString const& other) {
                return other.endsWith(common, Qt::CaseInsensitive);
            }))
            break;
        folder.truncate(split);
        for (QString& other : otherFolders)
            other.chop(common.size());
    }
    QStringList const parts = folder.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString suffix;
    for (auto it = parts.crbegin(); it != parts.crend(); ++it) {
        suffix = suffix.isEmpty() ? *it : *it + delimiter + suffix;
        QString const tail = delimiter + suffix;
        if (std::ranges::none_of(otherFolders, [&suffix, &tail](QString const& other) {
                return other.compare(suffix, Qt::CaseInsensitive) == 0 || other.endsWith(tail, Qt::CaseInsensitive);
            }))
            return QDir::toNativeSeparators(suffix);
    }
    return QDir::toNativeSeparators(folder);
}

int recentLabelRoom(QMenu const& menu, QMenu const* parent, QScreen const& screen)
{
    QRect const work = screen.availableGeometry();
    QRect const anchor = parent ? parent->frameGeometry() : QRect{};
    int const space = anchor.isEmpty() ? work.width()
        : std::max(anchor.left() - work.left(), work.right() - anchor.right());
    QStyleOptionMenuItem item;
    item.initFrom(&menu);
    int const padding = menu.style()->sizeFromContents(QStyle::CT_MenuItem, &item, QSize(0, 0), &menu).width()
        + 2 * (menu.style()->pixelMetric(QStyle::PM_MenuPanelWidth, &item, &menu)
               + menu.style()->pixelMetric(QStyle::PM_MenuHMargin, &item, &menu));
    return std::max(0, space - padding);
}
}

void BoardWindow::showRecent(QMenu* menu)
{
    menu->clear();
    auto const recent = settings().value(QStringLiteral("board/recentProjects")).toStringList();
    struct RecentProject {
        QString path;
        QFileInfo info;
    };
    QList<RecentProject> available;
    for (QString const& path : recent) {
        QFileInfo const info(path);
        if (info.isFile())
            available.push_back({path, info});
    }
    auto const* parent = qobject_cast<QMenu const*>(menu->parentWidget());
    auto const* screen = parent ? parent->screen() : menu->screen();
    QFontMetrics const metrics = menu->fontMetrics();
    for (qsizetype row = 0; row < available.size(); ++row) {
        auto const& entry = available[row];
        auto const& path = entry.path;
        auto const& info = entry.info;
        QString const base = info.completeBaseName();
        QString const file = info.fileName();
        bool sameBase = false;
        QStringList otherFolders;
        for (auto const& other : available) {
            if (other.path == path || other.info.completeBaseName().compare(base, Qt::CaseInsensitive) != 0)
                continue;
            sameBase = true;
            if (other.info.fileName().compare(file, Qt::CaseInsensitive) == 0)
                otherFolders.push_back(other.info.absolutePath());
        }
        QString label = sameBase ? file : base;
        if (!otherFolders.isEmpty()) {
            QString const folder = distinguishingFolder(info.absolutePath(), otherFolders);
            label = tr("%1 (%2)").arg(file, folder);
            if (screen) {
                int const room = recentLabelRoom(*menu, parent, *screen);
                if (metrics.horizontalAdvance(label) > room) {
                    QString const ordinal = tr("recent item %1").arg(row + 1);
                    QString const pattern = tr("%1 (%2; %3)");
                    int const spare = room - metrics.horizontalAdvance(pattern.arg(file, QString{}, ordinal));
                    int const context = parent ? std::min(parent->width(), spare) : spare;
                    QString const brief = metrics.elidedText(folder, Qt::ElideMiddle, std::max(0, context));
                    label = brief.isEmpty() ? tr("%1 (%2)").arg(file, ordinal) : pattern.arg(file, brief, ordinal);
                    if (metrics.horizontalAdvance(label) > room)
                        label = base;
                }
            }
        }
        auto* action = menu->addAction(label.replace(QLatin1String("&"), QLatin1String("&&")));
        action->setToolTip(QDir::toNativeSeparators(path));
        connect(action, &QAction::triggered, this, [this, path] { openProject(path); });
    }
    if (menu->isEmpty())
        menu->addAction(tr("No recent projects"))->setEnabled(false);
    menu->addSeparator();
    auto* clear = menu->addAction(tr("Clear Recent Projects"));
    clear->setEnabled(!recent.isEmpty());
    connect(clear, &QAction::triggered, this, [] { settings().remove(QStringLiteral("board/recentProjects")); });
}
