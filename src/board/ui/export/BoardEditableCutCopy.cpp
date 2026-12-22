// Eclipse - prepare a separate editable cut without saving the open storyboard.
#include "board/ui/export/BoardExport.h"

#include "board/model/BoardDocument.h"
#include "board/model/BoardProjectFolder.h"
#include "board/model/BoardSoundtrackReference.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/export/BoardClosedPictureArt.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>
#include <optional>

#ifdef Q_OS_WIN
#include "board/ui/export/BoardLocalPictureSourceWindows.h"
#include "platform/LocalFolderStagingWindows.h"
#endif

namespace {
QString tr(char const* text) { return QCoreApplication::translate("BoardEditableCutCopy", text); }

void warning(QWidget& host, QString const& text)
{
    QMessageBox notice(QMessageBox::Warning, tr("Editable Cut Copy Not Created"), text, QMessageBox::Ok, &host);
    notice.setTextFormat(Qt::PlainText);
    notice.exec();
}

#ifdef Q_OS_WIN
namespace Local = local_files_windows;
namespace Reference = BoardSoundtrackReference;
constexpr qsizetype maxPanels = 32;
constexpr int maxFrames = 24000;
constexpr qint64 maxArtBytes = 48 * 1024 * 1024;

struct Range {
    qsizetype first;
    qsizetype last;
    int start;
    int end;

    QString name(int offset) const
    {
        return QStringLiteral("Editable_Cut_%1-%2").arg(BoardFrameNumbers::display(offset, start))
            .arg(BoardFrameNumbers::display(offset, end - 1));
    }
};

struct SoundChoice {
    Reference::Source source;
    Reference::EditableClip clip;
};

struct Choice {
    Range range;
    std::optional<SoundChoice> sound;
};

qsizetype rowAt(QVector<BoardSpan> const& spans, int scene, int panel)
{
    auto const key = qMakePair(scene, panel);
    auto const at = std::lower_bound(spans.cbegin(), spans.cend(), key,
        [](BoardSpan const& span, auto const& target) { return qMakePair(span.shot, span.panel) < target; });
    return at != spans.cend() && at->shot == scene && at->panel == panel ? at - spans.cbegin() : -1;
}

std::optional<Range> rangeAt(BoardProject const& project, QVector<BoardSpan> const& spans, qsizetype first,
                             qsizetype last, QString& issue)
{
    if (first < 0 || last < first || last >= spans.size()) {
        issue = tr("Choose the first and last whole panels in storyboard order.");
        return {};
    }
    auto const& start = spans[first];
    auto const& finish = spans[last];
    int const end = finish.start + finish.length;
    if (last - first + 1 > maxPanels || end - start.start > maxFrames) {
        issue = tr("Choose at most %1 panels and %2 frames for one copy.").arg(maxPanels).arg(maxFrames);
        return {};
    }
    if (qint64(project.startFrame) + start.start > BoardProject::maxStartFrame) {
        issue = tr("The first displayed frame is too high to keep its number in a new storyboard.");
        return {};
    }
    if (start.shot > 0 && start.panel == 0 && std::min(start.length, project.shots[start.shot].dissolve) > 1) {
        issue = tr("The first panel dissolves from a panel outside this cut. Include that panel or choose a later start.");
        return {};
    }
    return Range{first, last, start.start, end};
}

QString frameSummary(BoardProject const& project, Range const& range)
{
    return tr("%1 whole panels; displayed frames %2 to %3 inclusive (%4 frames).")
        .arg(range.last - range.first + 1).arg(BoardFrameNumbers::display(project.startFrame, range.start))
        .arg(BoardFrameNumbers::display(project.startFrame, range.end - 1)).arg(range.end - range.start);
}

QString omissions()
{
    return tr("Picture-only .ecb. Keeps editable artwork, layer flags, captions, holds and camera keys. "
              "No soundtrack, Library, private review data, project title details or source-file metadata. "
              "The open storyboard is not saved or switched.");
}

QString withSoundOmissions()
{
    return tr("Editable .ecb with the selected pictures and verified soundtrack overlap. No Library, private review data, "
              "project title details, source media paths or source-file metadata. The open storyboard is not saved or switched.");
}

QString soundSummary(BoardProject const& project, Range const& range, Reference::EditableClip const& clip)
{
    int const first = range.start + clip.localStart;
    QString result = tr("44,100 Hz %1 PCM: displayed frames %2 to %3 inclusive, %4 sample frames. "
                        "There is no clip on the %5 leading and %6 trailing frames.")
        .arg(clip.wave.format.channels == 1 ? tr("mono") : tr("stereo"))
        .arg(BoardFrameNumbers::display(project.startFrame, first))
        .arg(BoardFrameNumbers::display(project.startFrame, first + clip.length - 1))
        .arg(clip.wave.sampleFrames).arg(clip.localStart).arg(range.end - first - clip.length);
    if (clip.muted)
        result += tr("\nThe copied clip stays muted. The selected audio samples are still included.");
    return result;
}

QLabel* plain(QString const& text, QWidget& parent)
{
    auto* const label = new QLabel(text, &parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

void fit(QDialog& dialog, QWidget const& host, QSize size)
{
    QRect const area = host.screen()->availableGeometry().adjusted(12, 12, -12, -16);
    dialog.resize(size.boundedTo(area.size()));
    dialog.move(area.center() - QPoint(dialog.width() / 2, dialog.height() / 2));
}

bool artworkSupported(BoardProject const& project, QVector<BoardSpan> const& spans, Range const& range, QString& issue)
{
    qint64 remaining = maxArtBytes;
    for (qsizetype row = range.first; row <= range.last; ++row) {
        auto const& span = spans[row];
        auto const& item = project.shots[span.shot].panels[span.panel];
        qint64 const weight = BoardDocument::panelPickupWeight(item);
        if (weight < 0 || weight > remaining) {
            issue = tr("Scene %1, panel %2 exceeds the artwork limit. Choose a smaller cut.")
                .arg(span.shot + 1).arg(span.panel + 1);
            return false;
        }
        if (!board_closed_picture::supported(item)) {
            issue = tr("Scene %1, panel %2 has linked or unsupported artwork. Choose self-contained vector and ordinary embedded 8-bit artwork.")
                .arg(span.shot + 1).arg(span.panel + 1);
            return false;
        }
        remaining -= weight;
    }
    return true;
}

std::optional<Choice> chooseRange(QWidget& host, BoardProject const& project, QString const& sourcePath,
    QVector<BoardSpan> const& spans, BoardSpan const& current, std::function<QString()> const& block)
{
    QDialog dialog(&host);
    dialog.setObjectName(QStringLiteral("BoardEditableCutRange"));
    dialog.setWindowTitle(tr("Prepare Editable Cut Copy"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const intro = plain(omissions(), dialog);
    layout->addWidget(intro);
    auto* const grid = new QGridLayout;
    grid->addWidget(new QLabel(tr("Scene"), &dialog), 0, 1);
    grid->addWidget(new QLabel(tr("Panel"), &dialog), 0, 2);
    grid->addWidget(new QLabel(tr("First"), &dialog), 1, 0);
    grid->addWidget(new QLabel(tr("Last"), &dialog), 2, 0);
    auto const spin = [&](char const* id, QString const& label, int row, int col, int maximum, int value) {
        auto* const field = new QSpinBox(&dialog);
        field->setObjectName(QString::fromLatin1(id));
        field->setAccessibleName(label);
        field->setRange(1, maximum);
        field->setValue(value);
        field->setKeyboardTracking(false);
        grid->addWidget(field, row, col);
        return field;
    };
    int const scenes = int(project.shots.size());
    int const panels = int(project.shots[current.shot].panels.size());
    auto* const firstScene = spin("BoardEditableCutFirstScene", tr("First scene"), 1, 1, scenes, current.shot + 1);
    auto* const firstPanel = spin("BoardEditableCutFirstPanel", tr("First panel"), 1, 2, panels, current.panel + 1);
    auto* const lastScene = spin("BoardEditableCutLastScene", tr("Last scene"), 2, 1, scenes, current.shot + 1);
    auto* const lastPanel = spin("BoardEditableCutLastPanel", tr("Last panel"), 2, 2, panels, current.panel + 1);
    layout->addLayout(grid);
    auto* const detail = plain({}, dialog);
    detail->setObjectName(QStringLiteral("BoardEditableCutSummary"));
    layout->addWidget(detail);
    layout->addWidget(plain(tr("Original → New  |  Displayed frames (hold)"), dialog));
    auto* const rows = new QPlainTextEdit(&dialog);
    rows->setObjectName(QStringLiteral("BoardEditableCutMap"));
    rows->setAccessibleName(tr("Original and new scene and panel numbers"));
    rows->setReadOnly(true);
    rows->setLineWrapMode(QPlainTextEdit::NoWrap);
    rows->setMinimumHeight(0);
    layout->addWidget(rows, 1);
    auto* const includeSound = new QCheckBox(tr("Include &editable soundtrack"), &dialog);
    includeSound->setObjectName(QStringLiteral("BoardEditableCutIncludeSound"));
    includeSound->setToolTip(tr("Only the overlapping part of a matching local 44,100 Hz mono or stereo PCM WAV is copied."));
    layout->addWidget(includeSound);
    auto* const soundDetail = plain({}, dialog);
    soundDetail->setObjectName(QStringLiteral("BoardEditableCutSoundDetail"));
    layout->addWidget(soundDetail);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto* const next = buttons->button(QDialogButtonBox::Ok);
    next->setText(tr("Choose Folder..."));
    layout->addWidget(buttons);

    std::optional<Range> selected;
    std::optional<Reference::Source> pcmSource;
    std::optional<SoundChoice> sound;
    auto const sync = [&] {
        {
            QSignalBlocker const firstGuard(firstPanel), lastGuard(lastPanel);
            firstPanel->setMaximum(int(project.shots[firstScene->value() - 1].panels.size()));
            lastPanel->setMaximum(int(project.shots[lastScene->value() - 1].panels.size()));
        }
        QString issue = block();
        selected = issue.isEmpty() ? rangeAt(project, spans, rowAt(spans, firstScene->value() - 1, firstPanel->value() - 1),
            rowAt(spans, lastScene->value() - 1, lastPanel->value() - 1), issue) : std::nullopt;
        detail->setText(selected ? frameSummary(project, *selected) : issue);
        bool const wantsSound = includeSound->isChecked();
        sound.reset();
        intro->setText(wantsSound ? withSoundOmissions() : omissions());
        soundDetail->setVisible(wantsSound);
        if (!wantsSound) {
            pcmSource.reset();
        } else if (!selected) {
            soundDetail->setText(tr("Choose a valid range to check the soundtrack."));
        } else if (project.sound.asset.isEmpty()) {
            soundDetail->setText(tr("There is no soundtrack. Turn off this option to copy pictures only."));
        } else if (qint64(std::max(selected->start, project.sound.start))
                   >= std::min<qint64>(selected->end, qint64(project.sound.start) + project.sound.length)) {
            soundDetail->setText(tr("No soundtrack overlaps these panels. Turn off this option to copy pictures only."));
        } else {
            if (!pcmSource)
                pcmSource = Reference::inspectEditableClip(project, sourcePath);
            if (!pcmSource->issue.isEmpty()) {
                soundDetail->setText(pcmSource->issue);
            } else {
                auto const& last = spans.last();
                auto const plan = Reference::prepareEditableClip(project.sound, project.fps, project.startFrame,
                    {selected->start, selected->end, last.start + last.length}, pcmSource->format);
                if (plan.issue.isEmpty()) {
                    sound.emplace(SoundChoice{*pcmSource, plan});
                    soundDetail->setText(soundSummary(project, *selected, plan));
                } else {
                    soundDetail->setText(plan.issue);
                }
            }
        }
        next->setEnabled(selected.has_value() && (!wantsSound || sound.has_value()));
        QStringList labels;
        if (selected) {
            int newPanel = 1;
            auto const& at = spans[selected->first];
            for (qsizetype row = selected->first; row <= selected->last; ++row) {
                auto const& source = spans[row];
                if (source.panel == 0)
                    newPanel = 1;
                labels.append(tr("S%1 P%2 → S%3 P%4 | %5–%6 (%7)")
                    .arg(source.shot + 1).arg(source.panel + 1)
                    .arg(source.shot - at.shot + 1).arg(newPanel)
                    .arg(BoardFrameNumbers::display(project.startFrame, source.start))
                    .arg(BoardFrameNumbers::display(project.startFrame, source.start + source.length - 1)).arg(source.length));
                ++newPanel;
            }
        }
        rows->setPlainText(labels.join(u'\n'));
    };
    for (auto* field : {firstScene, firstPanel, lastScene, lastPanel})
        QObject::connect(field, &QSpinBox::valueChanged, &dialog, sync);
    QObject::connect(includeSound, &QCheckBox::toggled, &dialog, sync);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        for (auto* field : {firstScene, firstPanel, lastScene, lastPanel})
            field->interpretText();
        sync();
        if (!selected || (includeSound->isChecked() && !sound))
            return;
        QString issue;
        if (!artworkSupported(project, spans, *selected, issue)) {
            detail->setText(issue);
            return;
        }
        dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    sync();
    fit(dialog, host, QSize(460, 332));
    firstScene->setFocus();
    if (dialog.exec() != QDialog::Accepted || !selected)
        return {};
    return Choice{*selected, sound};
}

bool confirm(QWidget& host, BoardProject const& project, QVector<BoardSpan> const& spans, Range const& range,
             QString const& destination, Reference::EditableClip const* clip)
{
    QDialog dialog(&host);
    dialog.setObjectName(QStringLiteral("BoardEditableCutConfirm"));
    dialog.setWindowTitle(tr("Create a Separate Editable Cut"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto const& first = spans[range.first];
    auto const& last = spans[range.last];
    layout->addWidget(plain(tr("Scene %1, panel %2 to scene %3, panel %4.\n%5")
        .arg(first.shot + 1).arg(first.panel + 1).arg(last.shot + 1).arg(last.panel + 1)
        .arg(frameSummary(project, range)), dialog));
    if (clip) {
        layout->addWidget(plain(withSoundOmissions(), dialog));
        layout->addWidget(plain(soundSummary(project, range, *clip), dialog));
    } else {
        layout->addWidget(plain(omissions(), dialog));
    }
    auto* const path = new QPlainTextEdit(QDir::toNativeSeparators(destination), &dialog);
    path->setObjectName(QStringLiteral("BoardEditableCutPath"));
    path->setAccessibleName(tr("New editable Storyboard file"));
    path->setReadOnly(true);
    path->setMaximumHeight(66);
    layout->addWidget(plain(tr("New Storyboard file (existing files will not be replaced):"), dialog));
    layout->addWidget(path);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto* const create = buttons->button(QDialogButtonBox::Ok);
    create->setObjectName(QStringLiteral("BoardEditableCutCreate"));
    create->setText(clip ? tr("Create Cut Copy with Soundtrack") : tr("Create Picture-Only Cut Copy"));
    auto* const cancel = buttons->button(QDialogButtonBox::Cancel);
    cancel->setDefault(true);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    fit(dialog, host, QSize(460, clip ? 317 : 255));
    cancel->setFocus();
    return dialog.exec() == QDialog::Accepted;
}

BoardProject cutFrom(BoardProject const& project, QVector<BoardSpan> const& spans, Range const& range)
{
    BoardProject copy;
    copy.name = range.name(project.startFrame);
    copy.width = project.width;
    copy.height = project.height;
    copy.fps = project.fps;
    copy.startFrame = project.startFrame + range.start;
    copy.captionFields.clear();
    QSet<QString> usedFields;
    int previous = -1;
    for (qsizetype row = range.first; row <= range.last; ++row) {
        auto const& span = spans[row];
        auto const& scene = project.shots[span.shot];
        if (span.shot != previous) {
            copy.shots.append({scene.name, scene.sequence, scene.act, {}, row == range.first ? 0 : scene.dissolve, scene.namesLocked});
            previous = span.shot;
        }
        auto panel = scene.panels[span.panel];
        panel.reviewStatus = BoardPanel::ReviewStatus::NotMarked;
        panel.reviewExchangeId.clear();
        panel.reviewNote.clear();
        panel.reviewCues.clear();
        for (auto& layer : panel.layers) {
            layer.drawing.scanInfo.clear();
            for (auto& picture : layer.drawing.pictures) {
                picture.file.clear();
                picture.sourceFrame = 0;
            }
        }
        for (auto const& caption : panel.captions)
            usedFields.insert(caption.field.trimmed().toCaseFolded());
        copy.shots.last().panels.append(std::move(panel));
    }
    auto const ordinary = Storyboard::defaultCaptionFields();
    for (auto const& field : project.captionFields)
        if (ordinary.contains(field, Qt::CaseInsensitive) || usedFields.contains(field.trimmed().toCaseFolded()))
            copy.captionFields.append(field);
    return copy;
}
#endif
} // namespace

void BoardExport::editableCut(QMainWindow& owner, QWidget& host, BoardDocument const& document,
                               int shot, int panel, std::function<QString()> const& block)
{
#ifdef Q_OS_WIN
    QPointer<QWidget> const alive(&host);
    auto const stillCurrent = [&] {
        if (!alive)
            return false;
        QString const issue = block();
        if (!issue.isEmpty())
            owner.statusBar()->showMessage(issue, 6000);
        return issue.isEmpty();
    };
    if (!stillCurrent())
        return;
    auto const source = !document.isLegacyProject() && document.packPath().isEmpty()
        ? board_review_art::localSource(document.path()) : std::nullopt;
    if (!source) {
        warning(host, tr("Editable Cut Copy requires an open plain Storyboard in a local Windows NTFS folder. "
                         "Packed and legacy boards are not supported by this command."));
        return;
    }

    BoardProject const project = document.project();
    auto const spans = project.spans();
    qsizetype const at = rowAt(spans, shot, panel);
    if (at < 0)
        return;
    auto const choice = chooseRange(host, project, source->path, spans, spans[at], block);
    if (!choice || !stillCurrent())
        return;
    auto const& range = choice->range;

    QDir initial = QFileInfo(source->path).absoluteDir();
    initial.cdUp();
    QFileDialog picker(&host, tr("Choose Parent Folder for the Editable Cut"), initial.absolutePath());
    picker.setObjectName(QStringLiteral("BoardEditableCutDestination"));
    picker.setFileMode(QFileDialog::Directory);
    picker.setOption(QFileDialog::ShowDirsOnly);
    picker.setOption(QFileDialog::DontResolveSymlinks);
    picker.setOption(QFileDialog::ReadOnly);
    // In small work areas the standard Qt folder picker fits when resized, but
    // its usual starting rectangle puts the Choose button beyond the screen.
    QSize const room = host.screen()->availableGeometry().size() - QSize(24, 28);
    if (picker.size().boundedTo(room) != picker.size())
        fit(picker, host, picker.size());
    if (picker.exec() != QDialog::Accepted || !stillCurrent())
        return;

    QString const folder = range.name(project.startFrame);
    auto const path = Local::absolute(picker.selectedFiles().value(0));
    QString const prefix = QStringLiteral(".eclipse-cut-");
    constexpr qsizetype longestAsset = sizeof("/elements/drawings/") - 1 + 64 + sizeof(".ecd") - 1;
    if (!path || path->parts.isEmpty()
        || path->text().size() + 1 + std::max(prefix.size() + 32, folder.size()) + longestAsset > Local::maxPath) {
        warning(host, tr("Choose an existing local NTFS parent folder with room for the new artwork filenames."));
        return;
    }
    auto const output = Local::directory(*path, FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY);
    if (!output) {
        warning(host, tr("The parent must be a writable local NTFS folder without links."));
        return;
    }
    QString const destination = QDir(path->text()).filePath(folder + u'/' + folder + QStringLiteral(".ecb"));
    QString issue;
    std::unique_ptr<Reference::PinnedWave> audio;
    if (choice->sound) {
        audio = Reference::PinnedWave::openEditableClip(project, source->path, choice->sound->source, choice->sound->clip, &issue);
        if (!audio) {
            warning(host, issue);
            return;
        }
    }
    if (!confirm(host, project, spans, range, destination, choice->sound ? &choice->sound->clip : nullptr) || !stillCurrent())
        return;
    auto const published = [&] {
        auto const fail = [&](char const* message) { issue = tr(message); return false; };
        auto const input = board_local_picture::pinSource(source->path);
        if (!input || input->stamp != *source)
            return fail("The source storyboard changed or is unavailable. Reopen Review to prepare the current cut.");
        auto const reviewed = Local::directory(*path);
        if (!reviewed || reviewed->ids != output->ids)
            return fail("The reviewed parent folder moved or changed. No editable cut was published.");
        if (std::find(output->ids.cbegin(), output->ids.cend(), input->parent.identity()) != output->ids.cend())
            return fail("Choose a parent outside the source storyboard folder.");
        if (!Local::absent(output->leaf(), folder))
            return fail("The editable cut folder already exists or is unavailable. Nothing is replaced.");

        Local::StagedFolder stage(output->leaf(), prefix);
        if (!stage.isValid())
            return fail("Could not create a temporary sibling folder. No editable cut was published.");
        auto const copy = cutFrom(project, spans, range);
        auto const stageFile = [&](QString const& name, QByteArray const& bytes) { return stage.addFolderFile(name, bytes); };
        bool const written = audio ? BoardProjectFolder::writeEditableCutWithSound(copy, *audio, stageFile, &issue)
                                   : BoardProjectFolder::writeEditableCut(copy, stageFile, &issue);
        if (!written)
            return false;
        if (audio && (!stillCurrent() || !audio->sourceUnchanged()))
            return fail("The storyboard or soundtrack changed. No editable cut was published.");
        auto const latest = Local::inspect(input->handle, false);
        if (!latest || board_local_picture::sourceStamp(source->path, *latest) != *source)
            return fail("The source storyboard changed. No editable cut was published.");
        if (!Local::inspect(output->leaf(), true) || !stage.publish(output->leaf(), folder))
            return fail("Could not publish the new folder. Existing files were not replaced.");
        return true;
    }();
    audio.reset();
    if (published)
        owner.statusBar()->showMessage(tr("Editable cut copy created at %1. The open storyboard was not saved.")
            .arg(QDir::toNativeSeparators(destination)), 6000);
    else if (alive)
        warning(host, issue);
#else
    Q_UNUSED(owner);
    Q_UNUSED(document);
    Q_UNUSED(shot);
    Q_UNUSED(panel);
    Q_UNUSED(block);
    warning(host, tr("Editable Cut Copy currently requires a local Windows NTFS folder."));
#endif
}
