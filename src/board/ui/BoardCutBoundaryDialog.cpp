// Eclipse - review and adjust one cut, without rippling the Storyboard.
#include "board/ui/BoardWindow.h"

#include <QApplication>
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
#include <QScrollBar>
#include <QSpinBox>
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
    cut->setToolTip(tr("Adjust the cut after the selected panel without moving later panels or the soundtrack."));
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

void BoardWindow::showCutBoundary(QWidget& source)
{
    if (source.visibleRegion().isEmpty() || QApplication::activeModalWidget())
        return;
    auto const notice = [&](QString const& reason) {
        statusBar()->showMessage(reason, 5500);
        QToolTip::showText(source.mapToGlobal(QPoint(0, source.height())), reason, &source);
    };
    auto const unavailable = [this]() -> QString {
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
    };
    if (QString const reason = unavailable(); !reason.isEmpty()) {
        notice(reason);
        return;
    }

    auto const address = m_selected;
    auto const [shot, left] = address;
    auto const cut = m_document.inspectCutAfter(shot, left);
    if (!cut.issue.isEmpty()) {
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
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || address != m_selected || frame != m_timeline->frame() || path != m_document.path() || pack != m_document.packPath()) {
        notice(staleMessage);
        return;
    }
    if (QString const reason = unavailable(); !reason.isEmpty()) {
        notice(reason);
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
