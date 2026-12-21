#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"
#include "board/ui/export/BoardExport.h"
#include "canvas/export/StoryboardPdf.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QStatusBar>
#include <QVBoxLayout>

void BoardWindow::exportBoard(QString const& operation)
{
    if (m_document.path().isEmpty() || m_exporting)
        return;
    if (operation == QLatin1String("review")) {
        if (m_captions && m_captions->hasUncommittedPanelEdit()) {
            statusBar()->showMessage(tr("Review Sheet not exported. Finish or cancel the panel name or duration edit in the Inspector."), 6000);
            return;
        }
        QScopedValueRollback<bool> const exporting(m_exporting, true);
        BoardExport::reviewSheet(*this, m_document, m_selected.first, m_selected.second);
        return;
    }
    bool const animation = operation == QLatin1String("animation");
    bool const selectedScene = operation == QLatin1String("animation-scene");
    bool const sceneRange = operation == QLatin1String("animation-range");
    auto const canExportAnimation = [this, selectedScene, sceneRange] {
        auto const* canvas = m_stage->canvas();
        if (canvas->hasTextEntryDraft() || canvas->textEntryComposing()) {
            statusBar()->showMessage(sceneRange ? tr("Scene batch not exported. Use Go to Stage to finish or cancel the text.")
                : tr("Animation scene not exported. Use Go to Stage to finish or cancel the text."), 4500);
            return false;
        }
        if ((selectedScene || sceneRange) && m_captions && m_captions->hasUncommittedPanelEdit()) {
            statusBar()->showMessage(sceneRange ? tr("Scene batch not exported. Finish or cancel the panel name or duration edit in the Inspector.")
                : tr("Animation scene not exported. Finish or cancel the panel name or duration edit in the Inspector."), 6000);
            return false;
        }
        return true;
    };
    if ((animation || selectedScene || sceneRange) && !canExportAnimation())
        return;
    QScopedValueRollback<bool> const exporting(m_exporting, true);
    if (selectedScene) {
        BoardExport::selectedAnimationScene(*this, m_document, m_selected.first, canExportAnimation);
        return;
    }
    if (sceneRange) {
        BoardExport::selectedAnimationRange(*this, m_document, m_selected.first, canExportAnimation);
        return;
    }
    m_playback->stop();
    BoardProject const project = m_document.project();
    QString const projectFile = m_document.path();
    QDir const directory = QFileInfo(projectFile).dir();
    QString output;
    QString error;
    bool ok = false;
    auto appendSuffix = [this](QString& path, QString const& suffix) {
        path += suffix;
        return !QFileInfo::exists(path) || QMessageBox::question(this, tr("Export"),
            tr("Replace the existing file “%1”?").arg(QFileInfo(path).fileName())) == QMessageBox::Yes;
    };
    if (operation == QLatin1String("pdf")) {
        auto const profiles = StoryboardPdf::profiles();
        QHash<QString, int> counts;
        for (auto const& profile : profiles)
            ++counts[profile.name()];
        QSet<QString> used;
        for (auto it = counts.cbegin(); it != counts.cend(); ++it)
            if (it.value() == 1)
                used.insert(it.key());

        QDialog chooser(this);
        chooser.setWindowTitle(tr("Export PDF"));
        auto* const layout = new QVBoxLayout(&chooser);
        auto* const label = new QLabel(tr("Page Layout"), &chooser);
        auto* const layouts = new QComboBox(&chooser);
        label->setBuddy(layouts);
        layout->addWidget(label);
        layout->addWidget(layouts);
        for (auto const& profile : profiles) {
            QString const name = profile.name();
            QString caption = name;
            if (counts.value(name) > 1) {
                QString const kind = profile.flag(QStringLiteral("builtIn")) ? tr("Built-in") : tr("Saved");
                caption = tr("%1 (%2)").arg(name, kind);
                for (int ordinal = 2; used.contains(caption); ++ordinal)
                    caption = tr("%1 (%2 %3)").arg(name, kind).arg(ordinal);
                used.insert(caption);
            }
            layouts->addItem(caption);
        }
        auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &chooser);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &chooser, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &chooser, &QDialog::reject);
        layouts->setFocus();
        if (chooser.exec() != QDialog::Accepted)
            return;
        int const profile = layouts->currentIndex();
        if (profile < 0 || profile >= profiles.size())
            return;
        output = QFileDialog::getSaveFileName(this, tr("Export PDF"), directory.filePath(project.name + QStringLiteral(".pdf")), tr("PDF (*.pdf)"));
        if (output.isEmpty())
            return;
        if (!output.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive) && !appendSuffix(output, QStringLiteral(".pdf")))
            return;
        ok = BoardExport::pdf(project, projectFile, output, profiles[profile], &error);
    } else if (operation == QLatin1String("csv")) {
        output = QFileDialog::getSaveFileName(this, tr("Export Captions CSV"), directory.filePath(project.name + QStringLiteral(".csv")),
            tr("CSV (*.csv)"));
        if (output.isEmpty())
            return;
        if (!output.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive) && !appendSuffix(output, QStringLiteral(".csv")))
            return;
        Storyboard::Naming naming;
        naming.customPanelNames = true;
        naming.showTotal = false;
        Storyboard board = project.timeline();
        board.start = project.startFrame;
        QByteArray const csv = board.captionsCsv(project.fps, false, naming);
        QSaveFile file(output);
        ok = file.open(QIODevice::WriteOnly) && file.write(csv) == csv.size() && file.commit();
        if (!ok)
            error = file.errorString();
    } else if (animation) {
        QString const parent = QFileDialog::getExistingDirectory(this, tr("Choose a Folder for Animation Export"), directory.absolutePath());
        if (parent.isEmpty())
            return;
        output = QDir(parent).filePath(project.name + tr(" Animation"));
        ok = BoardExport::animation(project, projectFile, output, &error);
    } else {
        bool const movie = operation == QLatin1String("movie");
        bool transparent = false;
        if (movie) {
            QString const mp4 = tr("MP4 Video (*.mp4)");
            QString const mov = tr("QuickTime MOV with Alpha (*.mov)");
            QString selected = mp4;
            output = QFileDialog::getSaveFileName(this, tr("Export Animatic"), directory.filePath(project.name),
                                                   mp4 + QStringLiteral(";;") + mov, &selected);
            if (output.isEmpty())
                return;
            if (QFileInfo(output).suffix().isEmpty()
                && !appendSuffix(output, selected == mov ? QStringLiteral(".mov") : QStringLiteral(".mp4")))
                return;
            transparent = QFileInfo(output).suffix().compare(QLatin1String("mov"), Qt::CaseInsensitive) == 0;
        } else {
            QString const parent = QFileDialog::getExistingDirectory(this, tr("Choose a Folder for the PNG Sequence"), directory.absolutePath());
            if (parent.isEmpty())
                return;
            auto const background = QMessageBox::question(this, tr("Export PNG Sequence"), tr("Use a transparent background?"),
                QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::No);
            if (background == QMessageBox::Cancel)
                return;
            transparent = background == QMessageBox::Yes;
            output = QDir(parent).filePath(project.name + tr(" Frames"));
        }
        QProgressDialog progress(tr("Exporting frames..."), tr("Cancel"), 0, m_timeline->length(), this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(250);
        auto report = [&](int frame) {
            progress.setValue(frame);
            return !progress.wasCanceled();
        };
        ok = movie ? BoardExport::movie(project, projectFile, output, transparent, report, &error)
                   : BoardExport::images(project, output, transparent, report, &error);
        if (progress.wasCanceled())
            return;
    }
    if (ok)
        statusBar()->showMessage(tr("Exported to %1").arg(QDir::toNativeSeparators(output)), 6000);
    else
        QMessageBox::warning(this, tr("Export"), error);
}
