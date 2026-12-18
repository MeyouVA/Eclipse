#include "board/ui/BoardWindow.h"
#include "board/model/BoardArchive.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardPlayback.h"
#include "actions/theme/AppSettings.h"

#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QStatusBar>

void BoardWindow::archiveProject(QString const& operation)
{
    QString const current = m_document.path();
    if (current.isEmpty())
        return;
    bool const backup = operation == QLatin1String("backup");
    if (!backup) {
        if (m_document.packPath().isEmpty()) {
            saveWithStageDraft(DraftSaveDestination::PackedCopy);
            return;
        }
        auto const* canvas = m_stage->canvas();
        if (canvas->hasTextEntryDraft() || canvas->textEntryComposing()) {
            saveWithStageDraft(DraftSaveDestination::CurrentPack);
            return;
        }
    }

    m_playback->stop();
    if (!backup) {
        QString error;
        if (!saveChanges())
            return;
        if (!m_document.commitPack(&error)) {
            QMessageBox::warning(this, tr("Save and Pack"), error);
            return;
        }
        statusBar()->showMessage(tr("Packed into %1").arg(QDir::toNativeSeparators(m_document.packPath())), 6000);
        return;
    }
    QString const title = tr("Back Up Storyboard");
    QFileInfo const info(m_document.packPath().isEmpty() ? current : m_document.packPath());
    QString const name = info.completeBaseName() + tr(" Backup %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HHmmss")));
    QFileDialog dialog(this, title, info.absolutePath(), tr("Storyboard ZIP Archive (*.zip)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("zip"));
    dialog.selectFile(name + QStringLiteral(".zip"));
    if (dialog.exec() != QDialog::Accepted)
        return;
    QString const path = dialog.selectedFiles().value(0);
    QString error;
    storeView();
    if (!BoardArchive::pack(m_document.project(), current, path, &error)) {
        QMessageBox::warning(this, title, error);
        return;
    }
    statusBar()->showMessage(tr("Archive saved to %1").arg(QDir::toNativeSeparators(path)), 6000);
}

void BoardWindow::restoreArchive()
{
    QString const title = tr("Restore and Open Backup");
    QString const initial = m_document.path().isEmpty()
        ? settings().value(QStringLiteral("board/welcome/directory")).toString()
        : QFileInfo(m_document.path()).absolutePath();
    QString const archive = QFileDialog::getOpenFileName(this, title, initial, tr("Storyboard Archive (*.zip *.ecbz)"));
    if (archive.isEmpty())
        return;
    QString const parent = QFileDialog::getExistingDirectory(this, tr("Choose a Folder for the Restored Project"),
        QFileInfo(archive).absolutePath());
    BoardPackCache::Entry drop;
    ProjectLeave leave;
    if (parent.isEmpty() || !confirmDiscard(leave) || !settlePack(&drop) || !validProjectLeave(leave))
        return;
    m_playback->stop();
    QString error;
    QString const restored = BoardArchive::restore(archive, parent, &error);
    if (restored.isEmpty()) {
        QMessageBox::warning(this, title, error);
        return;
    }
    if (loadProject(restored, &leave))
        dropPackCache(drop);
}
