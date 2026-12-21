// Eclipse - review and prepare a separate editable scene without opening or saving the current scene.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/io/StoryboardReferenceBundle.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollArea>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>

void MainWindow::onActionPrepareStoryboardReferenceScene()
{
    namespace Ref = storyboard_reference;
    if (m_preparingStoryboardReference || QApplication::activeModalWidget())
        return;
    auto const title = tr("Prepare Storyboard Reference Scene");
    auto const warning = [&](QString const& text) {
        QMessageBox box(QMessageBox::Information, title, text, QMessageBox::Ok, this);
        box.setObjectName(QStringLiteral("StoryboardReferenceNotice"));
        box.setTextFormat(Qt::PlainText);
        box.exec();
    };
#ifndef Q_OS_WIN
    warning(tr("Preparing a Storyboard reference scene currently requires a local Windows NTFS folder."));
    return;
#endif
    QScopedValueRollback<bool> preparing(m_preparingStoryboardReference, true);
    auto unavailable = [&]() -> QString {
        if (m_playTimer.isActive())
            return tr("Pause playback before preparing a Storyboard reference scene.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it. No scene was saved.");
        if (m_canvas->planeInputActive() || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before preparing a Storyboard reference scene.");
        return {};
    };
    if (auto const block = unavailable(); !block.isEmpty()) {
        warning(block);
        return;
    }

    QString const original = m_path;
    QObject observation;
    bool changed = false;
    connect(m_document, &Document::changed, &observation, [&] { changed = true; });
    auto ready = [&] {
        return !changed && m_path == original && unavailable().isEmpty();
    };

    auto execPicker = [](QFileDialog& picker) {
        QSize const room = picker.parentWidget()->screen()->availableGeometry().size() - QSize(24, 34);
        QSize const preferred = picker.sizeHint();
        if (!room.isEmpty() && preferred != preferred.boundedTo(room))
            picker.resize(preferred.boundedTo(room));
        return picker.exec();
    };

    QString manifest;
    {
        QFileDialog picker(this, tr("Choose Storyboard Picture Range Index"), QString(),
                           tr("Storyboard picture range (picture-range.json)"));
        picker.setObjectName(QStringLiteral("StoryboardReferenceInput"));
        picker.setFileMode(QFileDialog::ExistingFile);
        picker.setOption(QFileDialog::DontResolveSymlinks);
        if (execPicker(picker) != QDialog::Accepted || !ready())
            return;
        manifest = picker.selectedFiles().value(0);
        if (manifest.isEmpty())
            return;
    }

    auto run = [&](QWidget& owner, QString const& id, auto const& work) {
        QProgressDialog progress(tr("Preparing the reference scene..."), tr("Cancel"), 0, 1, &owner);
        progress.setObjectName(id);
        progress.setWindowTitle(title);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(0);
        progress.setAutoClose(false);
        progress.setAutoReset(false);
        bool cancelled = false;
        connect(&progress, &QProgressDialog::canceled, &progress, [&] { cancelled = true; });
        progress.show();
        return work([&](int done, int total, QString const& label) {
            if (cancelled || progress.wasCanceled() || !ready())
                return false;
            progress.setLabelText(label);
            if (progress.maximum() != total + 1)
                progress.setRange(0, total + 1);
            progress.setValue(done);
            QApplication::processEvents();
            return !cancelled && !progress.wasCanceled() && ready();
        });
    };

    QString issue;
    Ref::Plan plan;
    auto const inspected = run(*this, QStringLiteral("StoryboardReferenceVerify"),
        [&](Ref::Progress const& step) { return plan.verify(manifest, step, issue); });
    if (inspected != Ref::Result::Complete) {
        if (inspected == Ref::Result::Failed)
            warning(issue);
        return;
    }

    QDialog review(this);
    review.setObjectName(QStringLiteral("StoryboardReferenceReview"));
    review.setWindowTitle(title);
    review.setWindowModality(Qt::WindowModal);
    auto* const shell = new QVBoxLayout(&review);
    auto* const scroll = new QScrollArea(&review);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumHeight(95);
    auto* const body = new QWidget(scroll);
    auto* const content = new QVBoxLayout(body);
    content->setContentsMargins(0, 0, 3, 0);
    auto addText = [&](QString const& id, QString const& text) {
        auto* const label = new QLabel(text, body);
        label->setObjectName(id);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        content->addWidget(label);
        return label;
    };
    auto const& bundle = plan.contents();
    addText(QStringLiteral("StoryboardReferenceSummary"),
        tr("Storyboard frames %1 to %2 become Animation frames 1 to %3. %4 × %5 pixels at %6 fps.")
        .arg(bundle.frames.first().label).arg(bundle.frames.last().label).arg(bundle.frames.size())
        .arg(bundle.size.width()).arg(bundle.size.height()).arg(QString::number(bundle.fps, 'g', 13)));
    addText(QStringLiteral("StoryboardReferenceDescription"),
        tr("The pictures are baked into a locked bitmap layer, with an empty Drawing layer for new art. "
           "The original artwork, camera controls and captions are not copied. Your open scene stays as it is."));
    QString audio = tr("Pictures only. This range has no soundtrack.");
    if (auto const& sound = bundle.audio) {
        audio = tr("Aligned WAV: %1 Hz, %2, 16-bit PCM, %3 sample frames. Sample zero starts on Animation frame 1.")
            .arg(sound->rate).arg(sound->channels == 1 ? tr("mono") : tr("stereo")).arg(sound->samples);
        using State = Ref::Audio::State;
        switch (sound->state) {
        case State::Source:
            audio += u' ' + tr("Lead silence: %1 samples. Tail silence: %2 samples.").arg(sound->lead).arg(sound->tail);
            break;
        case State::Muted: audio += u' ' + tr("The WAV is silent because the exported soundtrack was muted."); break;
        case State::OutsideClip: audio += u' ' + tr("The WAV is silent because the range did not overlap the soundtrack."); break;
        case State::AfterSource: audio += u' ' + tr("The WAV is silent because the range was beyond the available trimmed sound."); break;
        }
    }
    addText(QStringLiteral("StoryboardReferenceAudio"), audio);

    auto* const frames = new QTreeWidget(body);
    frames->setObjectName(QStringLiteral("StoryboardReferenceFrames"));
    frames->setAccessibleName(tr("Storyboard to Animation frame mapping"));
    frames->setRootIsDecorated(false);
    frames->setUniformRowHeights(true);
    frames->setHeaderLabels({tr("Storyboard"), tr("Animation"), tr("Scene / Panel")});
    frames->header()->setSectionResizeMode(QHeaderView::Stretch);
    frames->setMinimumHeight(92);
    for (qsizetype i = 0; i < bundle.frames.size(); ++i) {
        auto const& frame = bundle.frames.at(i);
        auto const place = tr("%1 / %2 · %3%4").arg(frame.scene).arg(frame.panel).arg(frame.panelFrame)
            .arg(frame.dissolve ? tr(" (blend)") : QString());
        auto* const row = new QTreeWidgetItem(frames,
            {QString::number(frame.label), QString::number(i + 1), place});
        row->setToolTip(2, place);
    }
    content->addWidget(frames, 1);
    auto* const placement = addText(QStringLiteral("StoryboardReferenceDestination"),
        tr("New folder: %1. Choose an existing parent folder; nothing will be replaced.").arg(plan.folderName()));
    auto* const feedback = addText(QStringLiteral("StoryboardReferenceIssue"), {});
    feedback->hide();
    scroll->setWidget(body);
    shell->addWidget(scroll, 1);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &review);
    auto* const browse = buttons->addButton(tr("Choose Folder..."), QDialogButtonBox::ActionRole);
    auto* const create = buttons->addButton(tr("Create Scene"), QDialogButtonBox::ActionRole);
    browse->setObjectName(QStringLiteral("StoryboardReferenceChooseParent"));
    create->setObjectName(QStringLiteral("StoryboardReferenceCreate"));
    browse->setAutoDefault(false);
    create->setAutoDefault(false);
    create->setEnabled(false);
    shell->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &review, &QDialog::reject);
    auto report = [&](QString const& text) {
        feedback->setText(text);
        feedback->setVisible(!text.isEmpty());
        if (!text.isEmpty())
            scroll->ensureWidgetVisible(feedback);
    };
    auto const changedMessage = tr("The open scene changed. Nothing was saved. Close this review and start again.");
    connect(m_document, &Document::changed, &review, [&] {
        create->setEnabled(false);
        browse->setEnabled(false);
        report(changedMessage);
    });
    QString selected;
    connect(browse, &QPushButton::clicked, &review, [&] {
        if (!ready())
            return;
        QFileDialog picker(&review, tr("Choose Parent Folder for the Reference Scene"),
                           selected.isEmpty() ? QFileInfo(manifest).absoluteDir().absoluteFilePath(QStringLiteral("..")) : selected);
        picker.setObjectName(QStringLiteral("StoryboardReferenceParent"));
        picker.setFileMode(QFileDialog::Directory);
        picker.setOption(QFileDialog::ShowDirsOnly);
        picker.setOption(QFileDialog::DontResolveSymlinks);
        int const answer = execPicker(picker);
        review.activateWindow();
        if (answer != QDialog::Accepted || !ready()) {
            if (browse->isEnabled())
                browse->setFocus(Qt::OtherFocusReason);
            return;
        }
        selected = picker.selectedFiles().value(0);
        auto const why = plan.selectParent(selected, original);
        create->setEnabled(why.isEmpty());
        if (why.isEmpty()) {
            placement->setText(tr("Will create: %1").arg(QDir::toNativeSeparators(QDir(selected).filePath(plan.folderName()))));
            create->setFocus(Qt::OtherFocusReason);
        } else {
            placement->setText(tr("New folder: %1. Choose a different parent folder.").arg(plan.folderName()));
        }
        report(why);
    });
    connect(create, &QPushButton::clicked, &review, [&] {
        if (!ready()) {
            report(changedMessage);
            return;
        }
        auto const result = run(review, QStringLiteral("StoryboardReferencePublish"),
            [&](Ref::Progress const& step) { return plan.publish(step, issue); });
        if (result == Ref::Result::Complete) {
            review.accept();
        } else {
            review.activateWindow();
            report(result == Ref::Result::Failed ? issue
                : ready() ? tr("Cancelled. No scene folder was published.") : changedMessage);
        }
    });
    QSize const room = screen()->availableGeometry().size() - QSize(30, 36);
    review.resize(QSize(550, 435).boundedTo(room));
    browse->setFocus(Qt::OtherFocusReason);
    if (review.exec() == QDialog::Accepted && !plan.output().isEmpty())
        statusBar()->showMessage(tr("Created Storyboard reference scene: %1").arg(QDir::toNativeSeparators(plan.output())), 8500);
}