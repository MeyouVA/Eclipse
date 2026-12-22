// Eclipse - adjust one cut or review a fixed-span Storyboard timing pass.
#include "board/ui/BoardWindow.h"
#include "board/ui/BoardTimingAudition.h"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QComboBox>
#include <QIntValidator>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QPointer>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include "animation/ui/window/ElidedLabel.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardDockTitle.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"

namespace {

class CutBoundaryButton final : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && hasFocus() && isEnabled() && !visibleRegion().isEmpty()
            && !QApplication::activePopupWidget() && !QApplication::activeModalWidget()) {
            auto const* key = static_cast<QKeyEvent const*>(event);
            if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
                // The focused button's native activation must not start a remapped Play.
                event->accept();
                return true;
            }
        }
        return QToolButton::event(event);
    }
};

class CutOffsetSpinBox final : public QSpinBox {
public:
    using QSpinBox::QSpinBox;
    using QSpinBox::lineEdit;
};

class TimingPages final : public QStackedWidget {
public:
    explicit TimingPages(QWidget* parent) : QStackedWidget(parent)
    {
        connect(this, &QStackedWidget::currentChanged, this, [this] { updateGeometry(); });
    }
    QSize minimumSizeHint() const override
    {
        return currentWidget() ? currentWidget()->minimumSizeHint() : QStackedWidget::minimumSizeHint();
    }
    QSize sizeHint() const override
    {
        return currentWidget() ? currentWidget()->sizeHint() : QStackedWidget::sizeHint();
    }
};

QLabel* plain(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    return label;
}

ElidedLabel* literal(QString const& text, QString const& prefix, QWidget* parent)
{
    auto* const label = new ElidedLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setWidthMode(ElidedLabel::WidthMode::Readout);
    label->setFullText(text, QStringLiteral("<span>%1</span>").arg(text.toHtmlEscaped()), prefix, prefix);
    return label;
}

} // namespace

void BoardWindow::buildCutBoundaryControl()
{
    auto* const title = qobject_cast<BoardDockTitle*>(m_timelineDock->titleBarWidget());
    if (!title)
        return;
    auto* const cut = new CutBoundaryButton(title);
    cut->setObjectName(QStringLiteral("BoardAdjustCutButton"));
    cut->setText(tr("Cut"));
    cut->setAccessibleName(tr("Adjust Cut After Selected Panel"));
    cut->setToolTip(tr("Adjust the cut after the selected panel without moving later panels or the soundtrack. Choose Scene Timing Pass for several holds."));
    cut->setAccessibleDescription(cut->toolTip());
    cut->setAutoRaise(true);
    // Do not blur an Inspector field via pointer. A parked dock title can also
    // remain in Qt's tab chain even when none of it is exposed.
    auto const updateFocus = [cut](bool exposed) {
        cut->setFocusPolicy(exposed ? Qt::TabFocus : Qt::NoFocus);
        if (!exposed && cut->hasFocus())
            cut->clearFocus();
    };
    connect(m_timelineDock, &QDockWidget::visibilityChanged, cut, updateFocus);
    updateFocus(!title->visibleRegion().isEmpty());
    cut->setStyleSheet(QStringLiteral("QToolButton { padding: 0px 4px; border: 1px solid transparent; }"
                                       "QToolButton:hover { background-color: palette(button); }"
                                       "QToolButton:focus { border-color: palette(highlight); }"));
    title->addCaptionControl(*cut);
    connect(cut, &QToolButton::clicked, this, [this, cut] { showCutBoundary(*cut); });
}

QString BoardWindow::cutEditBlock() const
{
    if (m_playback->playing())
        return tr("Pause playback before adjusting the cut.");
    if (m_stage->canvas()->textEntryActive())
        return tr("Use Go to Stage to finish or cancel the text before adjusting the cut.");
    if (m_captions->hasUncommittedPanelEdit())
        return tr("Finish or cancel the pending panel name or duration before adjusting the cut.");
    if (m_captions->panelFieldHasFocus())
        return tr("Leave the panel name or duration field before adjusting the cut.");
    auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    if (caption && m_captions->isAncestorOf(caption))
        return tr("Leave the caption field before adjusting the cut so unfinished input stays in its editor.");
    if (m_stage->canvas()->planeInputActive())
        return tr("Finish or cancel the drawing gesture before adjusting the cut.");
    return {};
}

void BoardWindow::showCutBoundary(QWidget& source)
{
    if (source.visibleRegion().isEmpty() || QApplication::activeModalWidget())
        return;
    auto const notice = [&](QString const& reason) {
        statusBar()->showMessage(reason, 5500);
        QToolTip::showText(source.mapToGlobal(QPoint(0, source.height())), reason, &source);
    };
    if (QString const reason = cutEditBlock(); !reason.isEmpty()) {
        notice(reason);
        return;
    }

    auto const address = m_selected;
    auto const [shot, left] = address;
    auto const cut = m_document.inspectCutAfter(shot, left);
    if (!cut.issue.isEmpty()) {
        if (m_document.panel(shot, left)) {
            int const remaining = int(std::min<qsizetype>(BoardDocument::maxTimingPassPanels,
                m_document.project().shots[shot].panels.size() - left));
            for (int count = BoardDocument::minTimingPassPanels; count <= remaining; ++count) {
                if (m_document.inspectTimingPass(shot, left, count).issue.isEmpty()) {
                    showSceneTimingPass(source);
                    return;
                }
            }
        }
        notice(cut.issue);
        return;
    }
    int const frame = m_timeline->frame();
    int const first = m_timeline->panelStart(shot, left);
    int const originalCut = m_timeline->panelStart(shot, left + 1);
    auto const* const span = m_timeline->spanAt(frame);
    if (first < 0 || qint64(originalCut) != qint64(first) + cut.before || !span || qMakePair(span->shot, span->panel) != address)
        return;
    QString const path = m_document.path(), pack = m_document.packPath();
    BoardProject const& board = m_document.project();
    int const frameOffset = board.startFrame;
    QLocale const numbers;
    auto const displayed = [&](qint64 raw) { return numbers.toString(BoardFrameNumbers::display(frameOffset, raw)); };
    auto const range = [&](qint64 start, int count) {
        return count == 1 ? tr("Frame %1 (1 frame)").arg(displayed(start))
                          : tr("Frames %1 to %2 (%3 frames)").arg(displayed(start), displayed(start + count - 1), numbers.toString(count));
    };
    auto const& selectedScene = board.shots[shot];

    QDialog dialog(source.window());
    dialog.setObjectName(QStringLiteral("BoardAdjustCutDialog"));
    dialog.setWindowTitle(tr("Adjust Cut Boundary"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const message = plain(tr("Move the cut between these two panels. Their combined duration, later panels and soundtrack stay in place."), &dialog);
    message->setWordWrap(true);
    layout->addWidget(message);
    QString const scenePrefix = tr("Scene %1").arg(numbers.toString(shot + 1));
    auto* const sceneName = literal(tr("%1: %2").arg(scenePrefix, selectedScene.name), scenePrefix, &dialog);
    sceneName->setObjectName(QStringLiteral("BoardCutScene"));
    layout->addWidget(sceneName);

    auto* const grid = new QGridLayout;
    grid->setColumnStretch(0, 1);
    grid->addWidget(plain(tr("Panel"), &dialog), 0, 0);
    grid->addWidget(plain(tr("Current timing"), &dialog), 0, 1);
    grid->addWidget(plain(tr("Proposed timing"), &dialog), 0, 2);
    for (int i = 0; i < 2; ++i) {
        auto const& panel = selectedScene.panels[left + i];
        QString const prefix = tr("Panel %1").arg(numbers.toString(left + i + 1));
        auto* const name = literal(panel.name.isEmpty() ? prefix : tr("%1: %2").arg(prefix, panel.name), prefix, &dialog);
        name->setObjectName(i == 0 ? QStringLiteral("BoardCutBeforePanel") : QStringLiteral("BoardCutAfterPanel"));
        grid->addWidget(name, i + 1, 0);
    }
    grid->addWidget(plain(range(first, cut.before), &dialog), 1, 1);
    grid->addWidget(plain(range(originalCut, cut.after), &dialog), 2, 1);
    auto* const before = plain({}, &dialog);
    auto* const after = plain({}, &dialog);
    before->setObjectName(QStringLiteral("BoardCutBeforeTiming"));
    after->setObjectName(QStringLiteral("BoardCutAfterTiming"));
    grid->addWidget(before, 1, 2);
    grid->addWidget(after, 2, 2);
    layout->addLayout(grid);

    auto* const editRow = new QHBoxLayout;
    auto* const label = plain(tr("Move cut by (frames):"), &dialog);
    auto* const offset = new CutOffsetSpinBox(&dialog);
    offset->setObjectName(QStringLiteral("BoardCutOffset"));
    offset->setAccessibleName(tr("Move cut by frames"));
    offset->setAccessibleDescription(tr("Enter a negative number to move the cut earlier, or a positive number to move it later."));
    offset->setToolTip(offset->accessibleDescription());
    offset->setRange(cut.minimum, cut.maximum);
    offset->setValue(0);
    label->setBuddy(offset);
    editRow->addWidget(label);
    editRow->addWidget(offset);
    editRow->addStretch();
    layout->addLayout(editRow);

    auto* const status = plain({}, &dialog);
    status->setObjectName(QStringLiteral("BoardCutStatus"));
    status->setWordWrap(true);
    layout->addWidget(status);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Cut"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("BoardCutApply"));
    int constexpr switchToPass = 2;
    if (selectedScene.panels.size() - left >= BoardDocument::minTimingPassPanels) {
        auto* const timing = buttons->addButton(tr("Scene Timing Pass…"), QDialogButtonBox::ActionRole);
        timing->setObjectName(QStringLiteral("BoardSceneTimingPassButton"));
        timing->setAutoDefault(false);
        timing->setAccessibleDescription(tr("Review three or more consecutive holds instead, without applying this cut."));
        timing->setToolTip(timing->accessibleDescription());
        connect(timing, &QPushButton::clicked, &dialog, [&] { dialog.done(switchToPass); });
    }
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    QString const staleMessage = tr("The board or selected frame changed. Close this dialog and select the cut again.");
    bool stale = false;
    auto const refresh = [&] {
        bool const valid = !stale && offset->hasAcceptableInput();
        int const by = offset->value();
        qint64 const newCut = qint64(originalCut) + by;
        before->setText(valid ? range(first, cut.before + by) : QString());
        after->setText(valid ? range(newCut, cut.after - by) : QString());
        QString note;
        if (stale)
            note = staleMessage;
        else if (!valid)
            note = tr("Enter a whole number that keeps both panel durations valid.");
        else {
            note = tr("Current cut: project frame %1. Proposed cut: project frame %2.").arg(displayed(originalCut), displayed(newCut));
            if (frame >= newCut)
                note += tr(" The playhead will stay on the selected panel at its new last frame (%1).").arg(displayed(newCut - 1));
        }
        status->setText(note);
        apply->setEnabled(valid && by != 0);
    };
    auto const invalidate = [&] {
        stale = true;
        refresh();
    };
    connect(offset, &QSpinBox::valueChanged, &dialog, refresh);
    // Intermediate input (for example "-") does not change the spin value.
    // Disable Apply before a click could normalize it back to the old value.
    connect(offset->lineEdit(), &QLineEdit::textChanged, &dialog, refresh);
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int current) {
        if (current != frame)
            invalidate();
    });
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, [&](bool playing) {
        if (playing)
            invalidate();
    });
    refresh();
    dialog.setMinimumWidth(0);
    dialog.resize(QSize(528, 270).boundedTo(source.screen()->availableGeometry().size() - QSize(24, 32)));
    offset->setFocus();
    offset->selectAll();
    int const result = dialog.exec();
    if (result != QDialog::Accepted && result != switchToPass)
        return;
    if (stale || address != m_selected || frame != m_timeline->frame() || path != m_document.path() || pack != m_document.packPath()) {
        notice(staleMessage);
        return;
    }
    if (QString const reason = cutEditBlock(); !reason.isEmpty()) {
        notice(reason);
        return;
    }
    if (result == switchToPass) {
        showSceneTimingPass(source);
        return;
    }
    if (!offset->hasAcceptableInput() || offset->value() == 0)
        return;

    auto* const rail = m_timeline->horizontalScrollBar();
    int const pan = rail->value();
    QScopedValueRollback const follow(m_followedPanelOffset, std::optional<int>{frame - first});
    if (m_document.adjustCutAfter(shot, left, offset->value())) {
        rail->setValue(pan);
        statusBar()->showMessage(tr("Cut adjusted. Later panels and soundtrack stayed in place."), 5000);
    }
}

void BoardWindow::showSceneTimingPass(QWidget& source)
{
    if (source.visibleRegion().isEmpty() || QApplication::activeModalWidget())
        return;
    auto const notice = [&](QString const& reason) {
        statusBar()->showMessage(reason, 5500);
        QToolTip::showText(source.mapToGlobal(QPoint(0, source.height())), reason, &source);
    };
    if (QString const reason = cutEditBlock(); !reason.isEmpty()) {
        notice(reason);
        return;
    }

    auto const address = m_selected;
    auto const [shot, first] = address;
    auto const& board = m_document.project();
    int const frame = m_timeline->frame();
    auto const* const span = m_timeline->spanAt(frame);
    if (!span || qMakePair(span->shot, span->panel) != address || !m_document.panel(shot, first))
        return;
    int const start = span->start;
    auto const& scene = board.shots[shot];
    int const maximum = int(std::min<qsizetype>(BoardDocument::maxTimingPassPanels, scene.panels.size() - first));
    int constexpr minimum = BoardDocument::minTimingPassPanels;
    if (maximum < minimum)
        return;
    int const frameOffset = board.startFrame;
    QString const path = m_document.path(), packPath = m_document.packPath();
    QLocale const numbers;
    auto const display = [&](qint64 raw) { return numbers.toString(BoardFrameNumbers::display(frameOffset, raw)); };
    auto const range = [&](qint64 base, int hold) {
        return tr("%1–%2").arg(display(base), display(base + hold - 1));
    };
    QVector<BoardDocument::TimingPass> passes;
    for (int count = minimum; count <= maximum; ++count)
        passes.append(m_document.inspectTimingPass(shot, first, count));

    QScopedValueRollback<bool> const restoreRecoveryPolicy(m_timingPassAuditionOpen);
    QDialog dialog(source.window());
    dialog.setWindowTitle(tr("Scene Timing Pass"));
    dialog.setObjectName(QStringLiteral("BoardSceneTimingPassDialog"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const message = plain(tr("Start at the selected panel and choose a last panel. Change their holds without moving the soundtrack or later panels."), &dialog);
    message->setWordWrap(true);
    layout->addWidget(message);
    QString const scenePrefix = tr("Scene %1").arg(numbers.toString(shot + 1));
    auto* const sceneName = literal(tr("%1: %2").arg(scenePrefix, scene.name), scenePrefix, &dialog);
    sceneName->setObjectName(QStringLiteral("BoardSceneTimingPassScene"));
    layout->addWidget(sceneName);

    auto* const scope = new QComboBox(&dialog);
    scope->setObjectName(QStringLiteral("BoardSceneTimingPassScope"));
    scope->setAccessibleName(tr("Last panel in the timing pass"));
    scope->setAccessibleDescription(tr("Only the selected panel through this last panel is included."));
    auto* const scopeLabel = plain(tr("Last panel:"), &dialog);
    scopeLabel->setBuddy(scope);
    for (int count = minimum; count <= maximum; ++count)
        scope->addItem(tr("Panel %1").arg(numbers.toString(first + count)), count);
    auto* const scopeRow = new QHBoxLayout;
    scopeRow->addWidget(scopeLabel);
    scopeRow->addWidget(scope);
    scopeRow->addStretch();
    layout->addLayout(scopeRow);

    if (!board.reviewExchangeId.isEmpty()) {
        auto* const review = plain(tr("Existing review marks stay. Review marks files for the earlier cut will not match the new timing."), &dialog);
        review->setWordWrap(true);
        layout->addWidget(review);
    }

    auto* const scroll = new QScrollArea(&dialog);
    scroll->setObjectName(QStringLiteral("BoardSceneTimingPassScroll"));
    scroll->setAccessibleName(tr("Panel holds and inclusive project frames"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* const body = new QWidget(scroll);
    auto* const grid = new QGridLayout(body);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setColumnStretch(0, 1);
    grid->addWidget(plain(tr("Panel"), body), 0, 0);
    grid->addWidget(plain(tr("Current frames"), body), 0, 1);
    grid->addWidget(plain(tr("New hold"), body), 0, 2);
    grid->addWidget(plain(tr("Proposed frames"), body), 0, 3);
    struct TimingRow {
        ElidedLabel* panel;
        QLabel* current;
        QLineEdit* hold;
        QLabel* proposed;
    };
    QVector<TimingRow> rows;
    qint64 oldStart = start;
    for (int i = 0; i < maximum; ++i) {
        auto const& item = scene.panels[first + i];
        QString const prefix = tr("Panel %1").arg(numbers.toString(first + i + 1));
        auto* const name = literal(item.name.isEmpty() ? prefix : tr("%1: %2").arg(prefix, item.name), prefix, body);
        QString const oldHold = item.length == 1 ? tr("1 frame") : tr("%1 frames").arg(numbers.toString(item.length));
        auto* const original = plain(tr("%1\n%2").arg(range(oldStart, item.length), oldHold), body);
        auto* const hold = new QLineEdit(numbers.toString(item.length), body);
        auto* const validator = new QIntValidator(1, BoardDocument::maxTimingHold, hold);
        validator->setLocale(numbers);
        hold->setValidator(validator);
        hold->setAlignment(Qt::AlignRight);
        hold->setMaximumWidth(hold->fontMetrics().horizontalAdvance(numbers.toString(BoardDocument::maxTimingHold)) + 28);
        hold->setAccessibleName(tr("%1, new hold in frames").arg(name->fullText()));
        hold->setAccessibleDescription(tr("Current hold: %1. Current project frames: %2 to %3.")
            .arg(oldHold, display(oldStart), display(oldStart + item.length - 1)));
        name->setBuddy(hold);
        auto* const proposed = plain({}, body);
        auto const suffix = QString::number(i + 1);
        name->setObjectName(QStringLiteral("BoardSceneTimingPanel") + suffix);
        original->setObjectName(QStringLiteral("BoardSceneTimingCurrent") + suffix);
        hold->setObjectName(QStringLiteral("BoardSceneTimingHold") + suffix);
        proposed->setObjectName(QStringLiteral("BoardSceneTimingProposed") + suffix);
        grid->addWidget(name, i + 1, 0);
        grid->addWidget(original, i + 1, 1);
        grid->addWidget(hold, i + 1, 2);
        grid->addWidget(proposed, i + 1, 3);
        rows.append({name, original, hold, proposed});
        oldStart += item.length;
    }
    grid->setRowStretch(maximum + 1, 1);
    scroll->setWidget(body);
    auto* const pages = new TimingPages(&dialog);
    pages->setSizePolicy(scroll->sizePolicy());
    pages->addWidget(scroll);
    auto* const preview = new BoardTimingAudition(pages);
    pages->addWidget(preview);
    layout->addWidget(pages, 1);

    auto* const status = plain({}, &dialog);
    status->setObjectName(QStringLiteral("BoardSceneTimingPassStatus"));
    status->setWordWrap(true);
    layout->addWidget(status);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Timing Pass"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("BoardSceneTimingPassApply"));
    apply->setAutoDefault(false);
    auto* const audition = buttons->addButton(tr("Audition Timing"), QDialogButtonBox::ActionRole);
    audition->setObjectName(QStringLiteral("BoardSceneTimingPassAudition"));
    audition->setToolTip(tr("Play or scrub the original and proposed holds silently, without applying them."));
    audition->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool stale = false;
    QRect editorGeometry, auditionGeometry;
    auto const showingAudition = [&] { return pages->currentWidget() == preview; };
    auto const returnToTiming = [&] {
        if (!showingAudition())
            return;
        QRect restore = editorGeometry;
        // Keep any deliberate repositioning of this dialog while auditioning.
        if (dialog.geometry().topLeft() != auditionGeometry.topLeft())
            restore.moveTopLeft(dialog.geometry().topLeft());
        preview->clear();
        pages->setCurrentWidget(scroll);
        audition->setText(tr("Audition Timing"));
        scope->setEnabled(true);
        status->show();
        dialog.layout()->activate();
        if (restore.isValid())
            dialog.setGeometry(restore);
        m_timingPassAuditionOpen = false;
    };
    QString const staleMessage = tr("The board or selected frame changed. Close this dialog and review the timing again.");
    auto const countInScope = [&] { return scope->currentData().toInt(); };
    auto const readHolds = [&](int count) {
        QVector<int> values;
        for (int i = 0; i < count; ++i) {
            auto* const edit = rows[i].hold;
            bool numeric = false;
            int const value = numbers.toInt(edit->text(), &numeric);
            if (!edit->hasAcceptableInput() || !numeric || value < 1 || value > BoardDocument::maxTimingHold)
                return QVector<int>{};
            values.append(value);
        }
        return values;
    };
    auto const refresh = [&] {
        int const count = countInScope();
        auto const& pass = passes[count - minimum];
        auto const values = readHolds(count);
        qint64 proposedStart = start;
        for (int i = 0; i < rows.size(); ++i) {
            auto const& row = rows[i];
            bool const included = i < count;
            row.panel->setVisible(included);
            row.current->setVisible(included);
            row.hold->setVisible(included);
            row.proposed->setVisible(included);
            row.hold->setEnabled(!stale && pass.issue.isEmpty());
            if (included && !stale && !values.isEmpty()) {
                row.proposed->setText(range(proposedStart, values[i]));
                proposedStart += values[i];
            } else {
                row.proposed->clear();
            }
        }

        bool canApply = false, canAudition = false;
        QString note;
        if (stale)
            note = staleMessage;
        else if (!pass.issue.isEmpty())
            note = pass.issue;
        else if (values.isEmpty())
            note = tr("Enter a whole number from %1 to %2 for every hold.").arg(numbers.toString(1), numbers.toString(BoardDocument::maxTimingHold));
        else {
            qint64 const remaining = start + pass.total - proposedStart;
            note = tr("Total: %1 → %2 frames. ").arg(numbers.toString(pass.total), numbers.toString(proposedStart - start));
            if (remaining > 0)
                note += remaining == 1 ? tr("Add 1 frame to balance.") : tr("Add %1 frames to balance.").arg(numbers.toString(remaining));
            else if (remaining < 0)
                note += remaining == -1 ? tr("Remove 1 frame to balance.") : tr("Remove %1 frames to balance.").arg(numbers.toString(-remaining));
            else if (qint64(frame) >= qint64(start) + values.front())
                note += tr("The selected panel would no longer contain the playhead at %1. Cancel and move it earlier first.").arg(display(frame));
            else {
                note += tr("Balanced. Playhead stays at %1.").arg(display(frame));
                canApply = values != pass.holds;
                canAudition = true;
            }
        }
        status->setText(note);
        apply->setEnabled(canApply && !showingAudition());
        audition->setEnabled(showingAudition() || canAudition);
    };
    auto const invalidate = [&] {
        stale = true;
        returnToTiming();
        refresh();
    };
    auto const timingChanged = [&] {
        returnToTiming();
        refresh();
    };
    auto const current = [&, origin = QPointer<QWidget>(&source)] {
        return !stale && origin && origin->isVisible() && address == m_selected && frame == m_timeline->frame()
            && path == m_document.path() && packPath == m_document.packPath() && cutEditBlock().isEmpty();
    };
    connect(scope, &QComboBox::currentIndexChanged, &dialog, timingChanged);
    for (auto const& row : std::as_const(rows))
        connect(row.hold, &QLineEdit::textChanged, &dialog, timingChanged);
    connect(audition, &QPushButton::clicked, &dialog, [&] {
        if (showingAudition()) {
            timingChanged();
            audition->setFocus(Qt::OtherFocusReason);
            return;
        }
        refresh();
        if (!audition->isEnabled())
            return;
        if (!current()) {
            invalidate();
            return;
        }
        int const count = countInScope();
        auto const values = readHolds(count);
        QString issue;
        if (!preview->begin(m_document, shot, first, start, passes[count - minimum].holds, values, current, issue)) {
            status->setText(issue);
            return;
        }
        editorGeometry = dialog.geometry();
        m_timingPassAuditionOpen = true;
        pages->setCurrentWidget(preview);
        audition->setText(tr("Back to Timing"));
        scope->setEnabled(false);
        status->hide();
        apply->setEnabled(false);
        QRect const work = dialog.screen()->availableGeometry().adjusted(12, 12, -12, -16);
        dialog.resize(QSize(650, 510).expandedTo(editorGeometry.size()).boundedTo(work.size()));
        dialog.move(work.center() - QPoint(dialog.width() / 2, dialog.height() / 2));
        auditionGeometry = dialog.geometry();
        preview->focusFrame();
    });
    connect(&dialog, &QDialog::finished, &dialog, [&] {
        preview->clear();
        m_timingPassAuditionOpen = false;
    });
    connect(&source, &QObject::destroyed, &dialog, &QDialog::reject);
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        refresh();
        if (apply->isEnabled())
            dialog.accept();
    });
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(&m_document, &BoardDocument::panelReviewStatusChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int current) {
        if (current != frame)
            invalidate();
    });
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, [&](bool playing) {
        if (playing)
            invalidate();
    });
    refresh();
    dialog.resize(QSize(550, maximum > 5 ? 405 : 322).boundedTo(source.screen()->availableGeometry().size() - QSize(24, 32)));
    rows.front().hold->setFocus();
    rows.front().hold->selectAll();
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || address != m_selected || frame != m_timeline->frame()
        || path != m_document.path() || packPath != m_document.packPath()) {
        notice(staleMessage);
        return;
    }
    if (QString const reason = cutEditBlock(); !reason.isEmpty()) {
        notice(reason);
        return;
    }
    int const count = countInScope();
    auto const values = readHolds(count);
    if (values.isEmpty() || qint64(frame) >= qint64(start) + values.front())
        return;

    auto* const rail = m_timeline->horizontalScrollBar();
    int const pan = rail->value();
    QScopedValueRollback const follow(m_followedPanelOffset, std::optional<int>{frame - start});
    if (m_document.applyTimingPass(shot, first, passes[count - minimum].holds, values)) {
        rail->setValue(pan);
        statusBar()->showMessage(tr("Timing pass applied. The playhead, soundtrack and later panels stayed in place."), 5500);
    }
}
