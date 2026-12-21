// Eclipse - choose exact displayed frames and an optional aligned soundtrack before export.
#include "board/ui/export/BoardExport.h"

#include "board/model/BoardDocument.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/export/BoardPictureRange.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScreen>
#include <QStatusBar>
#include <QVBoxLayout>
#include <algorithm>

namespace {
namespace Pictures = board_picture_range;
namespace Reference = BoardSoundtrackReference;
QString tr(char const* text) { return QCoreApplication::translate("BoardPictureRange", text); }

QLabel* plain(QString const& text, QWidget& parent)
{
    auto* const label = new QLabel(text, &parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString position(BoardSpan const& span)
{
    return tr("Scene %1, panel %2").arg(span.shot + 1).arg(span.panel + 1);
}

void warning(QWidget& host, QString const& text)
{
    QMessageBox notice(QMessageBox::Warning, tr("Picture Range Not Exported"), text, QMessageBox::Ok, &host);
    notice.setTextFormat(Qt::PlainText);
    notice.exec();
}

struct Choice {
    Pictures::Plan picture;
    std::optional<Pictures::Soundtrack> soundtrack;
};

QString soundSummary(Reference::Plan const& plan)
{
    QString const format = tr("WAV: %1 Hz, %2, 16-bit PCM; %3 sample frames. Sample zero is picture frame %4.")
        .arg(plan.format.rate).arg(plan.format.channels == 1 ? tr("mono") : tr("stereo"))
        .arg(plan.sampleFrames).arg(plan.firstDisplay);
    using Silence = Reference::Plan::Silence;
    QString const silence = plan.silence == Silence::Muted ? tr("The soundtrack is muted. The WAV will be silent.")
        : plan.silence == Silence::OutsideClip ? tr("The soundtrack does not overlap these pictures. The WAV will be silent.")
        : plan.silence == Silence::AfterSource ? tr("This part of the clip is beyond the source audio. The WAV will be silent.")
        : (plan.lead || plan.tail) ? tr("Silence: %1 leading and %2 trailing sample frames.").arg(plan.lead).arg(plan.tail)
        : QString();
    return silence.isEmpty() ? format : format + u'\n' + silence;
}

std::optional<Choice> choose(QWidget& host, BoardProject const& project, QVector<BoardSpan> const& spans,
                             qsizetype panelRow, Pictures::Source const& source, std::function<QString()> const& block)
{
    auto const& panel = spans[panelRow];
    qsizetype sceneFirst = panelRow, sceneLast = panelRow;
    while (sceneFirst > 0 && spans[sceneFirst - 1].shot == panel.shot)
        --sceneFirst;
    while (sceneLast + 1 < spans.size() && spans[sceneLast + 1].shot == panel.shot)
        ++sceneLast;

    QDialog dialog(&host);
    dialog.setObjectName(QStringLiteral("BoardPictureRangeOptions"));
    dialog.setWindowTitle(tr("Export Picture Range"));
    auto* const layout = new QVBoxLayout(&dialog);
    QString const picturesOnly = source.packed
        ? tr("Export transparent full-size PNGs from the open pack's working cut, including accepted edits. No audio is read. The pack is not saved.")
        : tr("Make a new folder of transparent full-size PNGs and a picture index. No audio is read or exported. The storyboard is not saved.");
    auto* const description = plain(picturesOnly, dialog);
    layout->addWidget(description);
    auto* const audio = new QCheckBox(tr("Include aligned soundtrack &WAV"), &dialog);
    audio->setObjectName(QStringLiteral("BoardPictureRangeIncludeSoundtrack"));
    audio->setAccessibleDescription(tr("Add a WAV starting on the first chosen picture frame, from the storyboard's ordinary local PCM soundtrack."));
    layout->addWidget(audio);

    auto* const form = new QFormLayout;
    auto* const scopes = new QComboBox(&dialog);
    scopes->setObjectName(QStringLiteral("BoardPictureRangeScope"));
    scopes->addItem(tr("Selected Panel (%1)").arg(position(panel)));
    scopes->addItem(tr("Selected Scene (Scene %1)").arg(panel.shot + 1));
    scopes->addItem(tr("Frame Range"));
    form->addRow(tr("&Scope:"), scopes);
    auto* const first = new QLineEdit(QString::number(BoardFrameNumbers::display(project.startFrame, panel.start)), &dialog);
    auto* const last = new QLineEdit(QString::number(BoardFrameNumbers::display(project.startFrame, panel.start + panel.length - 1)), &dialog);
    first->setObjectName(QStringLiteral("BoardPictureRangeFirst"));
    last->setObjectName(QStringLiteral("BoardPictureRangeLast"));
    for (auto* field : {first, last}) {
        field->setMaxLength(10);
        field->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{1,10}")), field));
    }
    form->addRow(tr("&First displayed frame:"), first);
    form->addRow(tr("&Last displayed frame:"), last);
    layout->addLayout(form);
    auto* const detail = plain({}, dialog);
    detail->setObjectName(QStringLiteral("BoardPictureRangeSummary"));
    layout->addWidget(detail);
    auto* const sound = plain({}, dialog);
    sound->setObjectName(QStringLiteral("BoardPictureRangeSoundtrackSummary"));
    layout->addWidget(sound);
    auto* const problem = plain({}, dialog);
    problem->setObjectName(QStringLiteral("BoardPictureRangeProblem"));
    layout->addWidget(problem);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto* const next = buttons->button(QDialogButtonBox::Ok);
    next->setText(tr("Choose Folder..."));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    int const length = spans.last().start + spans.last().length;
    std::optional<Choice> selected;
    std::optional<Reference::Source> inspected;
    auto const update = [&] {
        auto const scope = scopes->currentIndex();
        bool const withSoundtrack = audio->isChecked();
        description->setText(withSoundtrack
            ? (source.packed ? tr("Export pictures from the open pack's working cut and an aligned WAV from its verified soundtrack. The pack is not saved.")
                             : tr("Make one new folder of full-size transparent PNGs, an aligned soundtrack WAV and an index. The storyboard is not saved."))
            : picturesOnly);
        sound->hide();
        bool const custom = scope == 2;
        form->setRowVisible(first, custom);
        form->setRowVisible(last, custom);
        int start = panel.start, end = panel.start + panel.length;
        if (scope == 1) {
            start = spans[sceneFirst].start;
            end = spans[sceneLast].start + spans[sceneLast].length;
        } else if (custom) {
            start = BoardFrameNumbers::index(project.startFrame, length, first->text().toLongLong());
            int const at = BoardFrameNumbers::index(project.startFrame, length, last->text().toLongLong());
            end = at < 0 ? 0 : at + 1;
        }
        selected.reset();
        QString issue = block();
        auto const picture = issue.isEmpty() ? Pictures::plan(project, spans, start, end, issue) : std::nullopt;
        if (picture) {
            auto const& range = *picture;
            QString const subject = range.firstRow == range.lastRow ? position(spans[range.firstRow])
                : tr("%1 to %2").arg(position(spans[range.firstRow]), position(spans[range.lastRow]));
            detail->setText(tr("%1\nFrames %2 to %3 inclusive: %4 PNG files, %5 x %6 pixels each.\n%7 to %8\nNew folder: %9")
                .arg(subject).arg(range.display(start)).arg(range.display(end - 1)).arg(range.count())
                .arg(range.size.width()).arg(range.size.height()).arg(range.fileName(start), range.fileName(end - 1), range.folderName(withSoundtrack)));
            Choice choice{range, {}};
            if (withSoundtrack) {
                if (!inspected)
                    inspected = Pictures::inspectSoundtrack(project, source);
                issue = inspected->issue;
                if (issue.isEmpty()) {
                    auto const plan = Reference::prepare(project.sound, project.fps, project.startFrame,
                        {range.first, range.end, length}, inspected->format);
                    issue = plan.issue;
                    if (issue.isEmpty()) {
                        choice.soundtrack = Pictures::Soundtrack{*inspected, plan};
                        sound->setText(soundSummary(plan));
                        sound->show();
                    }
                }
            }
            if (issue.isEmpty()) {
                selected = std::move(choice);
                if (source.packed)
                    problem->setText(withSoundtrack
                        ? tr("Choose a parent outside the pack's folder and working cache. Nothing is replaced. Limits: 192 MiB of PNGs and 96 MiB of PCM.")
                        : tr("Choose a parent outside the pack's folder and working cache. Nothing is replaced. Limit: 192 MiB of PNGs."));
                else
                    problem->setText(withSoundtrack
                        ? tr("Choose a parent outside the storyboard. No folder is replaced. Limits: 192 MiB of PNGs and 96 MiB of PCM.")
                        : tr("Choose an existing parent folder outside the storyboard folder. Existing picture folders are never replaced. PNGs are limited to 192 MiB per export."));
            } else {
                problem->setText(tr("%1 Uncheck Include aligned soundtrack WAV to export pictures only.").arg(issue));
            }
        } else {
            detail->setText(tr("Storyboard frames %1 to %2, inclusive.")
                .arg(BoardFrameNumbers::display(project.startFrame, 0)).arg(BoardFrameNumbers::display(project.startFrame, length - 1)));
            problem->setText(issue);
        }
        next->setEnabled(selected.has_value());
    };
    QObject::connect(audio, &QCheckBox::toggled, &dialog, [&] {
        inspected.reset();
        update();
    });
    QObject::connect(scopes, &QComboBox::currentIndexChanged, &dialog, update);
    QObject::connect(first, &QLineEdit::textChanged, &dialog, update);
    QObject::connect(last, &QLineEdit::textChanged, &dialog, update);
    update();
    dialog.resize(QSize(472, 240).boundedTo(host.screen()->availableGeometry().size() - QSize(24, 34)));
    scopes->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return {};
    return selected;
}
} // namespace

void BoardExport::pictureRange(QMainWindow& owner, QWidget& host, BoardDocument const& document,
                               int shot, int panel, std::function<QString()> const& block)
{
    QPointer<QWidget> const hostAlive(&host);
    auto const reportBlock = [&] {
        if (!hostAlive)
            return false;
        QString const message = block();
        if (!message.isEmpty())
            owner.statusBar()->showMessage(message, 6000);
        return message.isEmpty();
    };
    if (!reportBlock())
        return;
    auto const source = Pictures::currentSource(document);
    if (!source) {
        warning(host, document.packPath().isEmpty()
            ? tr("Picture ranges require a storyboard in a local Windows NTFS folder. Legacy and linked boards are not supported.")
            : tr("This pack's open working copy could not be verified. Picture ranges require a freshly unpacked project from ordinary local NTFS files. For recovered or unverified changes, save a separate Storyboard folder before exporting."));
        return;
    }

    BoardProject const project = document.project();
    auto const spans = project.spans();
    auto const found = std::find_if(spans.cbegin(), spans.cend(), [=](BoardSpan const& at) { return at.shot == shot && at.panel == panel; });
    if (found == spans.cend())
        return;
    auto const chosen = choose(host, project, spans, found - spans.cbegin(), *source, block);
    if (!chosen || !reportBlock())
        return;
    auto const& range = chosen->picture;
    bool const sound = chosen->soundtrack.has_value();
    if (auto const issue = Pictures::artworkProblem(project, spans, range); !issue.isEmpty()) {
        warning(host, issue);
        return;
    }
    if (Pictures::currentSource(document) != source) {
        warning(host, source->packed ? tr("The open pack, working copy or lock changed. Open the picture export again.")
                                     : tr("The source storyboard file changed or is unavailable. Open the picture export again."));
        return;
    }

    QDir startingFolder = QFileInfo(source->packed ? document.packPath() : document.path()).absoluteDir();
    startingFolder.cdUp();
    QFileDialog picker(&host, tr("Choose Parent Folder for the Picture Range"), startingFolder.absolutePath());
    picker.setObjectName(QStringLiteral("BoardPictureRangeDestination"));
    picker.setFileMode(QFileDialog::Directory);
    picker.setOption(QFileDialog::ShowDirsOnly);
    picker.setOption(QFileDialog::DontResolveSymlinks);
    if (picker.exec() != QDialog::Accepted || !reportBlock())
        return;
    QString const parent = picker.selectedFiles().value(0);
    if (parent.isEmpty())
        return;

    QString issue;
    auto outcome = Pictures::Result::Cancelled;
    {
        QProgressDialog progress(tr("Rendering transparent pictures..."), tr("Cancel"), 0, range.count() + (sound ? 2 : 1), &host);
        progress.setObjectName(QStringLiteral("BoardPictureRangeProgress"));
        progress.setWindowTitle(tr("Export Picture Range"));
        progress.setWindowModality(Qt::ApplicationModal);
        progress.setMinimumDuration(0);
        progress.setAutoClose(false);
        progress.setAutoReset(false);
        progress.show();
        outcome = Pictures::publish(project, spans, range, *source, parent, chosen->soundtrack, [&](int complete) {
            if (sound && complete == range.count() && progress.value() == complete) {
                QCoreApplication::processEvents();
            } else {
                progress.setLabelText(sound && complete == range.count() ? tr("Writing aligned soundtrack WAV...")
                    : complete >= range.count() ? tr("Checking the new folder...")
                    : tr("Rendering frame %1 (%2 of %3 pictures)...").arg(range.display(range.first + complete)).arg(complete + 1).arg(range.count()));
                progress.setValue(complete);
            }
            return !progress.wasCanceled() && reportBlock();
        }, issue);
    }
    if (outcome == Pictures::Result::Published) {
        QString const message = sound ? tr("%1 PNG pictures and the aligned soundtrack WAV exported to %2. The storyboard was not saved.")
            : tr("%1 PNG pictures exported to %2. The storyboard was not saved.");
        owner.statusBar()->showMessage(message.arg(range.count())
            .arg(QDir::toNativeSeparators(QDir(parent).filePath(range.folderName(sound)))), 6000);
    } else if (outcome == Pictures::Result::Failed && hostAlive) {
        warning(host, issue);
    }
}