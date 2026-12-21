// Eclipse - explicitly review and save a frame-aligned Storyboard soundtrack reference.
#include "board/ui/BoardWindow.h"

#include "animation/ui/window/ElidedLabel.h"
#include "board/model/BoardSoundtrackReference.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSpinBox>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include "board/ui/BoardTimeline.h"
#include <QComboBox>

#include <algorithm>

namespace {
QLabel* plain(QString const& caption, QWidget* parent)
{
    auto* const label = new QLabel(caption, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}


}

void BoardWindow::showSoundtrackWavMessage(QWidget& source, QString const& text)
{
    statusBar()->showMessage(text, 6500);
    if (m_timelineDock->isFloating())
        QToolTip::showText(source.mapToGlobal(QPoint(0, source.height())), text, &source);
}

void BoardWindow::showSoundtrackWavMenu(QWidget* source)
{
    if (!source || source->visibleRegion().isEmpty() || m_exporting || QApplication::activePopupWidget() || QApplication::activeModalWidget())
        return;
    if (QString const why = soundtrackWavBlock(); !why.isEmpty()) {
        showSoundtrackWavMessage(*source, why);
        return;
    }
    QString const boardPath = m_document.path();
    auto const selected = m_selected;
    int const frame = m_playback->frame();
    bool current = true;
    QMenu menu(source);
    menu.setObjectName(QStringLiteral("BoardSoundtrackWavMenu"));
    auto* const action = menu.addAction(tr("Export Soundtrack WAV..."));
    action->setObjectName(QStringLiteral("BoardExportSoundtrackWav"));
    auto const changed = [&] { current = false; menu.close(); };
    connect(&m_document, &BoardDocument::projectAboutToReset, &menu, changed);
    connect(&m_document, &BoardDocument::projectChanged, &menu, changed);
    connect(m_playback, &BoardPlayback::frameChanged, &menu, [&](int at) { if (at != frame) changed(); });
    if (menu.exec(source->mapToGlobal(QPoint(0, source->height()))) == action
        && current && boardPath == m_document.path() && selected == m_selected && frame == m_playback->frame())
        showSoundtrackWavExport(*source);
}

QString BoardWindow::soundtrackWavBlock() const
{
    if (m_document.path().isEmpty())
        return tr("Open a storyboard with a local soundtrack first.");
    if (m_playback->playing())
        return tr("Pause playback before exporting a soundtrack reference.");
    if (m_stage->canvas()->textEntryActive())
        return tr("Use Go to Stage to finish or cancel the text before exporting a soundtrack reference.");
    if (m_captions->hasUncommittedPanelEdit() || m_captions->panelFieldHasFocus())
        return tr("Finish or cancel the pending panel name or duration before exporting a soundtrack reference.");
    auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    if (caption && m_captions->isAncestorOf(caption))
        return tr("Leave the caption field before exporting a soundtrack reference.");
    if (m_stage->canvas()->planeInputActive())
        return tr("Finish or cancel the drawing gesture before exporting a soundtrack reference.");
    if (!m_document.packPath().isEmpty() || m_document.isLegacyProject())
        return tr("Soundtrack WAV export currently supports ordinary Storyboard folders, not packed or legacy projects.");
    return {};
}

void BoardWindow::showSoundtrackWavExport(QWidget& sourceButton)
{
    namespace Reference = BoardSoundtrackReference;
    if (QApplication::activeModalWidget() || m_exporting || sourceButton.visibleRegion().isEmpty())
        return;
    auto const notice = [this, &sourceButton](QString const& text) { showSoundtrackWavMessage(sourceButton, text); };
    if (QString const why = soundtrackWavBlock(); !why.isEmpty()) {
        notice(why);
        return;
    }

    QScopedValueRollback<bool> const exporting(m_exporting, true);
    BoardProject const storyboard = m_document.project();
    QString const boardPath = m_document.path();
    QPair<int, int> const picked = m_selected;
    int const clockFrame = m_playback->frame(), length = m_timeline->length();
    auto const spans = storyboard.spans();
    int const sceneCount = int(storyboard.shots.size());
    if (!length || !sceneCount || spans.isEmpty() || spans.last().start + spans.last().length != length)
        return;
    QVector<int> starts(sceneCount + 1, -1);
    starts[sceneCount] = length;
    BoardSpan selected{-1, -1, 0, 0};
    for (auto const& span : spans) {
        if (span.shot < 0 || span.shot >= sceneCount || span.length <= 0)
            return;
        if (starts[span.shot] < 0)
            starts[span.shot] = span.start;
        if (picked == qMakePair(span.shot, span.panel))
            selected = span;
    }
    if (selected.shot < 0 || starts.contains(-1))
        return;
    auto const inspected = Reference::inspect(storyboard, boardPath);
    if (!inspected.issue.isEmpty()) {
        notice(inspected.issue);
        return;
    }

    QWidget* const parent = sourceButton.window();
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("BoardSoundtrackWavOptions"));
    dialog.setWindowTitle(tr("Export Soundtrack WAV"));
    auto* const layout = new QVBoxLayout(&dialog);
    layout->addWidget(plain(tr("Save a new audio reference at the soundtrack's original sample rate. Sample zero is the first frame of the chosen range; picture and playback stay where they are."), &dialog));

    auto* const source = new ElidedLabel(&dialog);
    source->setObjectName(QStringLiteral("BoardSoundtrackWavSource"));
    source->setTextFormat(Qt::PlainText);
    source->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const title = tr("Project soundtrack: %1").arg(storyboard.sound.name);
    QString const prefix = tr("Project soundtrack:");
    QString const file = tr("Local audio: %1").arg(storyboard.sound.asset);
    QString const help = QStringLiteral("<span>%1</span><br><span>%2</span>").arg(title.toHtmlEscaped(), file.toHtmlEscaped());
    source->setFullText(title, help, prefix, prefix);
    source->setAccessibleDescription(file);
    layout->addWidget(source);

    enum ScopeOption { Panel, Scene, SceneRange, EntireStoryboard };
    auto* const scopeLabel = plain(tr("Scope:"), &dialog);
    auto* const scopes = new QComboBox(&dialog);
    scopes->setObjectName(QStringLiteral("BoardSoundtrackWavScope"));
    scopes->setAccessibleName(tr("Soundtrack export scope"));
    scopes->addItem(tr("Current Panel (Scene %1, Panel %2)").arg(selected.shot + 1).arg(selected.panel + 1), Panel);
    scopes->addItem(tr("Selected Scene (Scene %1)").arg(selected.shot + 1), Scene);
    scopes->addItem(tr("Scene Range"), SceneRange);
    scopes->addItem(tr("Entire Storyboard"), EntireStoryboard);
    scopes->setCurrentIndex(1);
    scopeLabel->setBuddy(scopes);
    layout->addWidget(scopeLabel);
    layout->addWidget(scopes);

    auto* const sceneRow = new QWidget(&dialog);
    auto* const row = new QHBoxLayout(sceneRow);
    row->setContentsMargins(0, 0, 0, 0);
    auto const ordinal = [&](QString const& title, QString const& id, int value) {
        auto* const text = plain(title, sceneRow);
        auto* const edit = new QSpinBox(sceneRow);
        edit->setObjectName(id);
        edit->setAccessibleName(title);
        edit->setRange(1, sceneCount);
        edit->setValue(value);
        text->setBuddy(edit);
        row->addWidget(text);
        row->addWidget(edit);
        return edit;
    };
    auto* const firstScene = ordinal(tr("First scene"), QStringLiteral("BoardSoundtrackWavFirstScene"), selected.shot + 1);
    auto* const lastScene = ordinal(tr("Last scene"), QStringLiteral("BoardSoundtrackWavLastScene"), std::min(sceneCount, selected.shot + 2));
    row->addStretch();
    layout->addWidget(sceneRow);

    auto* const range = plain({}, &dialog);
    auto* const mix = plain({}, &dialog);
    auto* const problem = plain({}, &dialog);
    range->setObjectName(QStringLiteral("BoardSoundtrackWavRange"));
    mix->setObjectName(QStringLiteral("BoardSoundtrackWavSilence"));
    problem->setObjectName(QStringLiteral("BoardSoundtrackWavStatus"));
    layout->addWidget(range);
    layout->addWidget(mix);
    layout->addWidget(problem);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const save = buttons->addButton(tr("Choose Output..."), QDialogButtonBox::ActionRole);
    save->setObjectName(QStringLiteral("BoardSoundtrackWavChooseOutput"));
    save->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool stale = false, leftPreview = false;
    QPointer<QFileDialog> pending;
    connect(&dialog, &QDialog::rejected, &dialog, [&] {
        leftPreview = true;
        if (pending)
            pending->reject();
    });
    Reference::Plan current;
    auto const resumePreview = [&] {
        // A dismissed native child can leave the options modal without a keyboard recipient.
        QTimer::singleShot(0, &dialog, [&] {
            if (!leftPreview && !pending && dialog.isVisible() && QApplication::activeModalWidget() == &dialog) {
                dialog.activateWindow();
                (save->isEnabled() ? save : buttons->button(QDialogButtonBox::Cancel))->setFocus(Qt::OtherFocusReason);
            }
        });
    };
    auto const announce = [&](QString const& text) { problem->setText(text); };
    auto const currentScope = [&]() -> Reference::Scope {
        int const option = scopes->currentData().toInt();
        if (option == Panel)
            return {selected.start, selected.start + selected.length, length};
        if (option == Scene)
            return {starts[selected.shot], starts[selected.shot + 1], length};
        if (option == SceneRange)
            return {starts[firstScene->value() - 1], starts[lastScene->value()], length};
        return {0, length, length};
    };
    auto const refresh = [&] {
        if (stale)
            return;
        bool const sceneRange = scopes->currentData().toInt() == SceneRange;
        sceneRow->setVisible(sceneRange);
        current = Reference::prepare(storyboard.sound, storyboard.fps, storyboard.startFrame, currentScope(), inspected.format);
        if (sceneRange && firstScene->value() > lastScene->value())
            current.issue = tr("The last scene must not be earlier than the first scene.");
        bool const ready = current.issue.isEmpty();
        save->setEnabled(ready && !pending);
        announce(ready ? tr("Choose a new .wav outside the storyboard's folder. Existing files are never replaced.") : current.issue);
        if (!ready) {
            range->clear();
            mix->clear();
            return;
        }
        QLocale const number;
        auto const n = [&](qint64 value) { return number.toString(value); };
        double const seconds = double(current.sampleFrames) / current.format.rate;
        range->setText(tr("Project frames %1–%2 (inclusive). %3 sample frames at %4 Hz, %5, 16-bit PCM (%6 s).")
            .arg(n(current.firstDisplay), n(current.lastDisplay), n(current.sampleFrames), n(current.format.rate),
                 current.format.channels == 1 ? tr("mono") : tr("stereo"), number.toString(seconds, 'f', 6)));
        switch (current.silence) {
        case Reference::Plan::Silence::Muted:
            mix->setText(tr("The soundtrack is muted. This range will contain only silence."));
            break;
        case Reference::Plan::Silence::OutsideClip:
            mix->setText(tr("The soundtrack does not overlap this range. It will contain only silence."));
            break;
        case Reference::Plan::Silence::AfterSource:
            mix->setText(tr("The source WAV ends before the samples needed for this range. It will contain only silence."));
            break;
        case Reference::Plan::Silence::None:
            mix->setText(tr("Source samples %1–%2 (zero-based, inclusive), unchanged gain. Lead silence: %3 sample frames. Tail silence: %4.")
                .arg(n(current.sourceFirst), n(current.sourceFirst + current.copy - 1), n(current.lead), n(current.tail)));
            break;
        }
    };

    auto const invalidate = [&] {
        stale = true;
        save->setEnabled(false);
        scopes->setEnabled(false);
        sceneRow->setEnabled(false);
        range->clear();
        mix->clear();
        announce(tr("The storyboard, selection or frame changed. Close and reopen to review the current range."));
    };
    auto const same = [&] {
        return !leftPreview && !stale && boardPath == m_document.path() && m_document.packPath().isEmpty()
            && picked == m_selected && clockFrame == m_playback->frame() && length == m_timeline->length();
    };
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int frame) { if (frame != clockFrame || picked != m_selected) invalidate(); });
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, [&](bool playing) { if (playing) invalidate(); });
    connect(scopes, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(firstScene, &QSpinBox::valueChanged, &dialog, refresh);
    connect(lastScene, &QSpinBox::valueChanged, &dialog, refresh);

    connect(save, &QPushButton::clicked, &dialog, [&] {
        if (pending)
            return;
        if (!same()) {
            invalidate();
            return;
        }
        if (QString const why = soundtrackWavBlock(); !why.isEmpty()) {
            announce(why);
            return;
        }
        auto const reviewed = current;
        if (!reviewed.issue.isEmpty())
            return;
        QDir defaultFolder(QFileInfo(boardPath).absolutePath());
        defaultFolder.cdUp();
        auto* const choose = new QFileDialog(&dialog, tr("Save Soundtrack WAV"), defaultFolder.absolutePath(), tr("WAV audio (*.wav)"));
        pending = choose;
        save->setEnabled(false);
        choose->setAttribute(Qt::WA_DeleteOnClose);
        choose->setObjectName(QStringLiteral("BoardSoundtrackWavDestination"));
        choose->setAcceptMode(QFileDialog::AcceptSave);
        choose->setFileMode(QFileDialog::AnyFile);
        choose->setOption(QFileDialog::DontConfirmOverwrite);
        choose->setOption(QFileDialog::DontResolveSymlinks);
        choose->setDefaultSuffix(QStringLiteral("wav"));
        choose->selectFile(tr("Soundtrack %1-%2.wav").arg(reviewed.firstDisplay).arg(reviewed.lastDisplay));
        connect(choose, &QFileDialog::finished, &dialog, [&, choose, reviewed](int result) {
            if (pending != choose)
                return;
            pending.clear();
            if (leftPreview)
                return;
            if (!same()) {
                invalidate();
                resumePreview();
                return;
            }
            save->setEnabled(current.issue.isEmpty());
            if (result != QDialog::Accepted) {
                resumePreview();
                return;
            }
            if (QString const why = soundtrackWavBlock(); !why.isEmpty()) {
                announce(why);
                resumePreview();
                return;
            }
            QString const destination = choose->selectedFiles().value(0);
            QString error;
            if (!Reference::saveNew(storyboard, boardPath, inspected, reviewed, destination,
                [&] { return same() && soundtrackWavBlock().isEmpty(); }, &error)) {
                announce(error);
                resumePreview();
                return;
            }
            notice(tr("Soundtrack WAV exported: %1").arg(QFileInfo(destination).fileName()));
            dialog.accept();
        });
        // Do not leave an inner event loop capable of publishing after the preview has been canceled.
        choose->QDialog::open();
    });

    refresh();
    auto const work = parent->screen()->availableGeometry();
    dialog.resize(QSize(470, dialog.sizeHint().height()).boundedTo((work.size() - QSize(26, 34)).expandedTo(QSize(1, 1))));
    QPoint const middle = parent->frameGeometry().center();
    int const x = work.left() + 9, y = work.top() + 9;
    dialog.move(std::clamp(middle.x() - dialog.width() / 2, x, std::max(x, work.right() - dialog.width() - 9)),
                std::clamp(middle.y() - dialog.height() / 2, y, std::max(y, work.bottom() - dialog.height() - 9)));
    scopes->setFocus();
    dialog.exec();
}
