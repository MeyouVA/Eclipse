#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardPlayback.h"
#include "board/model/BoardPackCache.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTextDocument>

namespace {

QString numberedCopyPath(QString const& path, QString const& projectName)
{
    QFileInfo const source(path);
    QDir const folder = source.dir();
    QString base = source.completeBaseName();
    static QRegularExpression const ending(QStringLiteral(" - v[0-9]{3,6}$"), QRegularExpression::CaseInsensitiveOption);
    base.remove(ending);
    if (base.isEmpty())
        base = projectName;
    QRegularExpression const version(QStringLiteral("\\A%1 - v([0-9]{3,6})\\.ecb\\z")
        .arg(QRegularExpression::escape(base)), QRegularExpression::CaseInsensitiveOption);
    int last = 0;
    for (auto const& name : folder.entryList(QDir::Files | QDir::Hidden))
        last = std::max(last, version.match(name).captured(1).toInt());
    if (last >= 999999)
        return {};
    return folder.filePath(QStringLiteral("%1 - v%2.ecb").arg(base).arg(last + 1, 3, 10, QLatin1Char('0')));
}

} // namespace

void BoardWindow::saveProjectAs()
{
    saveWithStageDraft(DraftSaveDestination::StandardCopy);
}

void BoardWindow::saveWithStageDraft(DraftSaveDestination destination)
{
    bool const numbered = destination == DraftSaveDestination::NumberedCopy;
    bool const currentPack = destination == DraftSaveDestination::CurrentPack;
    QString const sourcePath = m_document.path();
    if (sourcePath.isEmpty())
        return;
    auto* const canvas = m_stage->canvas();
    if (canvas->textEntryComposing()) {
        statusBar()->showMessage(currentPack ? tr("Finish composing the Stage text, then save and pack.")
            : tr("Finish composing the Stage text, then save the copy."), 4500);
        return;
    }

    bool const hasDraft = canvas->hasTextEntryDraft();
    QString const sourcePack = m_document.packPath();
    auto const address = m_selected;
    ProjectLeave copyText;
    if (hasDraft) {
        copyText.editor = canvas->textEntryEditor();
        copyText.revision = copyText.editor->document()->revision();
    }

    auto const metadata = hasDraft ? m_captions->pendingPanelEdit() : std::nullopt;
    std::optional<QSignalBlocker> pauseInspector;
    if (metadata)
        pauseInspector.emplace(metadata->editor);
    QPointer<QWidget> const focus = QApplication::focusWidget() ? QApplication::focusWidget() : focusWidget();
    bool copied = false;
    auto const restoreFocus = qScopeGuard([&] {
        pauseInspector.reset();
        if (!hasDraft)
            return;
        if (!copied && metadata && m_captions->matchesPendingPanelEdit(*metadata))
            m_captions->resumePanelEdit(*metadata);
        else if ((!copied || metadata) && focus && focus->isVisible() && focus->isEnabled())
            focus->setFocus(Qt::OtherFocusReason);
    });

    auto canCopy = [&] {
        bool const sameDraft = hasDraft ? copyText.matches(canvas->textEntryEditor()) && address == m_selected
            && m_stage->textLayerForPanel(address.first, address.second) >= 0
            && (!metadata || m_captions->matchesPendingPanelEdit(*metadata)) : !canvas->hasTextEntryDraft();
        if (sourcePath == m_document.path() && sourcePack == m_document.packPath() && sameDraft
            && !canvas->textEntryComposing() && (!numbered || canSaveNewVersion()))
            return true;
        QString const message = currentPack ? tr("The project or draft changed. The packed file was not saved.")
            : numbered ? tr("The project or draft changed. No numbered version was saved.")
            : tr("The project or draft changed while choosing a location. No copy was saved.");
        statusBar()->showMessage(message, 4500);
        return false;
    };
    auto prepareDraft = [&]() -> std::optional<BoardDocument::CopyDraft> {
        auto artwork = canvas->textEntryArtwork();
        if (!artwork) {
            statusBar()->showMessage(tr("The original Stage text could not be prepared. No copy was saved."), 4500);
            return std::nullopt;
        }
        BoardDocument::CopyDraft draft{viewForSave(), address.first, address.second,
            m_stage->textLayerForPanel(address.first, address.second), std::move(artwork->drawing), std::move(artwork->undoLabel), {}};
        if (metadata)
            draft.metadata = BoardDocument::CopyDraft::PanelEdit{metadata->shot, metadata->panel, metadata->frames, metadata->text};
        return draft;
    };

    QString chosen;
    if (numbered) {
        chosen = numberedCopyPath(sourcePath, m_document.project().name);
        if (chosen.isEmpty()) {
            QMessageBox::warning(this, tr("Save as New Version"), tr("No more numbered versions can be created."));
            return;
        }
    }

    m_playback->stop();
    if (currentPack) {
        if (!canCopy())
            return;
        auto const draft = prepareDraft();
        if (!draft)
            return;
        QString detail;
        if (!m_document.commitPackWithDraft(*draft, &detail)) {
            QMessageBox::warning(this, tr("Save and Pack"), detail);
            return;
        }
        copied = true;
        if (copyText.matches(canvas->textEntryEditor()))
            canvas->discardTextEntry();
        updateProjectState();
        if (!detail.isEmpty())
            QMessageBox::warning(this, tr("Save and Pack"), detail);
        else
            statusBar()->showMessage(tr("Packed into %1").arg(QDir::toNativeSeparators(sourcePack)), 6000);
        return;
    }

    bool const packedOnly = destination == DraftSaveDestination::PackedCopy;
    QString const title = packedOnly ? tr("Save as Packed Project") : tr("Save Storyboard As");
    std::optional<QFileDialog> picker;
    if (!numbered) {
        QFileInfo const source(sourcePath);
        QString const folderType = tr("Eclipse Storyboard (*.ecb)");
        QString const packedType = tr("Packed Eclipse Storyboard (*.ecbz)");
        auto* const dialog = &picker.emplace(this, title, source.absolutePath(),
            packedOnly ? packedType : folderType + QStringLiteral(";;") + packedType);
        dialog->setAcceptMode(QFileDialog::AcceptSave);
        if (packedOnly) {
            dialog->setDefaultSuffix(QStringLiteral("ecbz"));
            dialog->selectFile(source.completeBaseName() + QStringLiteral(".ecbz"));
        } else {
            dialog->setDefaultSuffix(QStringLiteral("ecb"));
            dialog->setOption(QFileDialog::DontConfirmOverwrite);
            QString const base = m_document.packPath().isEmpty() ? source.completeBaseName() : QFileInfo(m_document.packPath()).completeBaseName();
            dialog->selectFile(tr("%1 Copy").arg(base) + QStringLiteral(".ecb"));
            connect(dialog, &QFileDialog::filterSelected, dialog, [dialog, packedType](QString const& filter) {
                dialog->setDefaultSuffix(filter == packedType ? QStringLiteral("ecbz") : QStringLiteral("ecb"));
            });
        }
        if (dialog->exec() != QDialog::Accepted)
            return;
        chosen = dialog->selectedFiles().value(0);
    }
    if (packedOnly || BoardPackCache::isPack(chosen)) {
        // The dedicated packed chooser handles overwrite approval itself.
        if (!packedOnly && QFileInfo::exists(chosen) && QMessageBox::question(this, title,
                tr("Replace the existing packed project “%1”?").arg(QFileInfo(chosen).fileName())) != QMessageBox::Yes)
            return;
        if (!canCopy())
            return;
        if (!hasDraft) {
            savePacked(chosen);
            return;
        }
        auto draft = prepareDraft();
        if (!draft)
            return;
        auto const drop = BoardPackCache::forProject(sourcePath);
        auto const reset = connect(&m_document, &BoardDocument::projectAboutToReset, &copyText.scope, [&] {
            if (copyText.matches(canvas->textEntryEditor()))
                canvas->discardTextEntry();
        });
        QString error;
        auto const result = m_document.saveAsPacked(chosen, *draft, &error);
        disconnect(reset);
        if (result != BoardDocument::PackedCopyResult::Opened) {
            QMessageBox::warning(this, title, result == BoardDocument::PackedCopyResult::Written
                ? tr("The packed copy was saved but could not be opened. The original project is still open.\n%1").arg(error) : error);
            return;
        }
        copied = true;
        dropPackCache(drop);
        rememberProjectPath();
        restoreView();
        updateProjectState();
        statusBar()->showMessage(tr("Now working in the packed project %1").arg(QDir::toNativeSeparators(chosen)), 6000);
        return;
    }
    BoardPackCache::Entry drop;
    if (!canCopy() || !settlePack(&drop) || !canCopy())
        return;
    if (hasDraft) {
        auto draft = prepareDraft();
        if (!draft || !saveProjectCopy(chosen, &*draft))
            return;
        copied = true;
        if (copyText.matches(canvas->textEntryEditor()))
            canvas->discardTextEntry();
    } else {
        saveProjectCopy(chosen);
    }
    if (m_document.path() != sourcePath)
        dropPackCache(drop);
}

bool BoardWindow::canSaveNewVersion() const
{
    // Opening a pack loads an .ecb from the cache before its pack path is assigned.
    return !m_document.path().isEmpty() && m_document.packPath().isEmpty() && !BoardPackCache::isCachePath(m_document.path());
}

QString BoardWindow::numberedVersionHint()
{
    return tr("Use Save As to choose an .ecb file outside the pack cache.");
}

void BoardWindow::saveNewVersion()
{
    if (m_document.path().isEmpty())
        return;
    if (!canSaveNewVersion()) {
        updateNumberedVersionAction();
        statusBar()->showMessage(numberedVersionHint(), 5500);
        return;
    }
    saveWithStageDraft(DraftSaveDestination::NumberedCopy);
}

bool BoardWindow::saveProjectCopy(QString const& path, BoardDocument::CopyDraft const* draft)
{
    if (path.isEmpty())
        return false;
    m_playback->stop();
    QString error;
    if (!draft)
        storeView();
    if (!m_document.saveAs(path, &error, draft)) {
        QMessageBox::warning(this, tr("Save Storyboard Copy"), error);
        return false;
    }
    rememberProjectPath();
    updateProjectState();
    statusBar()->showMessage(tr("Saved %1").arg(QDir::toNativeSeparators(m_document.path())), 3500);
    return true;
}
