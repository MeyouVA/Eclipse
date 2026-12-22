// Eclipse - reuse bounded Storyboard camera motion without copying a panel.
#include "board/ui/BoardWindow.h"

#include "animation/ui/window/ElidedLabel.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"
#include "board/ui/export/BoardClosedPictureArt.h"
#include "board/ui/export/BoardRender.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace {
constexpr qsizetype shelfCapacity = 8;

QLabel* plain(QWidget& parent, QString const& text, char const* id = nullptr)
{
    auto* const label = new QLabel(text, &parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    if (id)
        label->setObjectName(QLatin1String(id));
    return label;
}
} // namespace

QString BoardWindow::cameraMoveEditorBlock() const
{
    if (m_document.path().isEmpty())
        return tr("Open an editable storyboard first.");
    if (m_playback->playing())
        return tr("Pause playback before using Camera Move Shelf.");
    if (m_stage->canvas()->textEntryActive())
        return tr("Use Go to Stage to finish or cancel the text before using Camera Move Shelf.");
    if (m_captions->hasUncommittedPanelEdit() || m_captions->panelFieldHasFocus())
        return tr("Finish or cancel the pending panel name or duration first.");
    auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    if (caption && m_captions->isAncestorOf(caption))
        return tr("Leave the caption editor before using Camera Move Shelf.");
    if (m_stage->canvas()->planeInputActive())
        return tr("Finish or cancel the drawing gesture before using Camera Move Shelf.");
    return {};
}

void BoardWindow::showCameraMoveMenu(QPoint const& point)
{
    auto* const button = m_cameraPoseButton;
    if (!button || button->visibleRegion().isEmpty() || QApplication::activePopupWidget()
        || QApplication::activeModalWidget() || m_cameraMoveShelfOpen)
        return;
    // Opening any native menu can move keyboard focus. Guard before even showing it.
    if (auto const blocked = cameraMoveEditorBlock(); !blocked.isEmpty()) {
        statusBar()->showMessage(blocked, 6500);
        return;
    }
    QString const path = m_document.path(), pack = m_document.packPath();
    QPair<int, int> const picked = m_selected;
    int const frame = m_timeline->frame();
    auto const* const owner = m_document.panel(picked.first, picked.second);
    int const undoIndex = m_document.undoStack()->index(), undoCount = m_document.undoStack()->count();
    auto const current = std::make_shared<bool>(true);
    auto* const menu = new QMenu(button);
    menu->setObjectName(QStringLiteral("BoardCameraMoveMenu"));
    auto* const open = menu->addAction(tr("Camera Move Shelf..."));
    open->setObjectName(QStringLiteral("BoardCameraMoveShelfAction"));
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    auto const invalidate = [current, menu] { *current = false; menu->close(); };
    connect(&m_document, &BoardDocument::projectAboutToReset, menu, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, menu, invalidate);
    connect(m_document.undoStack(), &QUndoStack::indexChanged, menu, invalidate);
    connect(m_playback, &BoardPlayback::playingChanged, menu, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, menu, [frame, invalidate](int at) { if (at != frame) invalidate(); });
    connect(open, &QAction::triggered, this, [this, current, path, pack, picked, frame, owner, undoIndex, undoCount] {
        // Release the native popup and its pointer/keyboard grab before creating the shelf.
        QTimer::singleShot(0, this, [this, current, path, pack, picked, frame, owner, undoIndex, undoCount] {
            if (*current && m_selected == picked && m_timeline->frame() == frame && m_document.path() == path
                && m_document.packPath() == pack && m_document.panel(picked.first, picked.second) == owner
                && m_document.undoStack()->index() == undoIndex && m_document.undoStack()->count() == undoCount)
                showCameraMoveShelf();
        });
    });
    menu->popup(button->mapToGlobal(point));
}

void BoardWindow::showCameraMoveShelf()
{
    if (QApplication::activeModalWidget() || m_cameraMoveShelfOpen)
        return;
    auto const message = [this](QString const& text) { statusBar()->showMessage(text, 6500); };
    if (auto const blocked = cameraMoveEditorBlock(); !blocked.isEmpty()) {
        message(blocked);
        return;
    }

    auto const address = m_selected;
    int const frame = m_timeline->frame();
    auto const* span = m_timeline->spanAt(frame);
    auto const* target = m_document.panel(address.first, address.second);
    if (!span || !target || address != qMakePair(span->shot, span->panel))
        return;
    int const start = span->start, hold = target->length;
    auto const& project = m_document.project();
    QSize const format(project.width, project.height);
    double const fps = project.fps;
    QString const path = m_document.path(), pack = m_document.packPath();
    auto* const history = m_document.undoStack();
    int const undoIndex = history->index(), undoCount = history->count(), cleanIndex = history->cleanIndex();
    QScopedValueRollback<bool> const opening(m_cameraMoveShelfOpen, true);
    bool stale = false;
    auto const stillCurrent = [&] {
        return !stale && m_document.path() == path && m_document.packPath() == pack && m_selected == address
            && m_timeline->frame() == frame && m_document.panel(address.first, address.second) == target
            && history->index() == undoIndex && history->count() == undoCount && history->cleanIndex() == cleanIndex
            && cameraMoveEditorBlock().isEmpty();
    };

    QString captureIssue;
    auto frozen = m_document.captureCameraMove(address.first, address.second, captureIssue);
    auto const weight = BoardDocument::panelPickupWeight(*target);
    bool const artwork = !m_document.cameraMoveTouchesDissolve(address.first, address.second)
        && weight >= 0 && board_closed_picture::supported(*target);
    QSize const pixels = format.scaled(QSize(208, 117), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    BoardProject view;
    if (artwork) {
        view.width = format.width();
        view.height = format.height();
        view.fps = fps;
        BoardPanel review;
        review.length = hold;
        review.layers = target->layers; // The compositor only sees bounded, already embedded target art.
        review.camera = target->camera;
        BoardShot shot;
        shot.panels.append(std::move(review));
        view.shots.append(std::move(shot));
    }

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("BoardCameraMoveShelfDialog"));
    dialog.setWindowTitle(tr("Camera Move Shelf"));
    auto* const layout = new QVBoxLayout(&dialog);
    layout->setSpacing(5);
    QLocale const locale;
    auto const number = [&](qint64 n) { return locale.toString(n); };
    auto const display = [&](qint64 i) { return number(BoardFrameNumbers::display(project.startFrame, i)); };
    QString const ordinal = tr("Scene %1, panel %2").arg(number(address.first + 1), number(address.second + 1));
    auto* const identity = plain(dialog, tr("%1 · %2 frames · at project frame %3")
        .arg(ordinal, number(hold), display(frame)), "BoardCameraMoveTarget");
    layout->addWidget(identity);
    auto* const names = new ElidedLabel(&dialog);
    names->setObjectName(QStringLiteral("BoardCameraMoveTargetNames"));
    names->setTextFormat(Qt::PlainText);
    names->setWidthMode(ElidedLabel::WidthMode::Readout);
    auto const& scene = project.shots[address.first];
    QString const named = tr("%1 / %2").arg(scene.name, target->name);
    names->setFullText(named, QStringLiteral("<span>%1</span>").arg(named.toHtmlEscaped()));
    layout->addWidget(names);

    auto* const captureRow = new QHBoxLayout;
    auto* const label = new QLineEdit(&dialog);
    label->setObjectName(QStringLiteral("BoardCameraMoveName"));
    label->setAccessibleName(tr("Name for a captured camera move"));
    label->setPlaceholderText(tr("New move name"));
    label->setMaxLength(48);
    auto* const take = new QPushButton(tr("Capture Move"), &dialog);
    take->setObjectName(QStringLiteral("BoardCameraMoveCapture"));
    captureRow->addWidget(label, 1);
    captureRow->addWidget(take);
    layout->addLayout(captureRow);

    auto* const shelfRow = new QHBoxLayout;
    auto* const shelf = new QComboBox(&dialog);
    shelf->setObjectName(QStringLiteral("BoardCameraMoveChoice"));
    shelf->setAccessibleName(tr("Camera moves captured in this storyboard session"));
    shelf->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    shelf->setMinimumContentsLength(13);
    auto* const remove = new QPushButton(tr("Remove"), &dialog);
    remove->setObjectName(QStringLiteral("BoardCameraMoveRemove"));
    remove->setToolTip(tr("Remove only this temporary move. No keys are deleted."));
    shelfRow->addWidget(shelf, 1);
    shelfRow->addWidget(remove);
    layout->addLayout(shelfRow);

    auto* const probeRow = new QHBoxLayout;
    auto* const probe = new QSpinBox(&dialog);
    probe->setObjectName(QStringLiteral("BoardCameraMoveFrame"));
    probe->setAccessibleName(tr("Preview panel frame; does not move the storyboard playhead"));
    probe->setRange(1, hold);
    probe->setKeyboardTracking(false);
    probe->setValue(frame - start + 1);
    auto* const probeLabel = plain(dialog, tr("Preview panel frame:"));
    probeLabel->setBuddy(probe);
    probeRow->addWidget(probeLabel);
    probeRow->addWidget(probe);
    probeRow->addStretch(1);
    layout->addLayout(probeRow);

    auto* const previews = new QHBoxLayout;
    auto const picture = [&](char const* id, QString const& title) {
        auto* const column = new QVBoxLayout;
        auto* const titleLabel = plain(dialog, title);
        titleLabel->setAlignment(Qt::AlignCenter);
        column->addWidget(titleLabel);
        auto* const image = plain(dialog, {}, id);
        image->setAlignment(Qt::AlignCenter);
        image->setMinimumSize(100, 70);
        image->setAccessibleName(title);
        column->addWidget(image, 1);
        previews->addLayout(column, 1);
        return image;
    };
    auto* const before = picture("BoardCameraMoveBefore", tr("Current framing"));
    auto* const after = picture("BoardCameraMoveAfter", tr("Saved move on this artwork"));
    layout->addLayout(previews, 1);
    auto* const detail = plain(dialog, {}, "BoardCameraMoveDetail");
    auto* const status = plain(dialog, {}, "BoardCameraMoveStatus");
    layout->addWidget(detail);
    layout->addWidget(status);
    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const apply = footer->addButton(tr("Apply Camera Move"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("BoardCameraMoveApply"));
    for (auto* button : {take, remove, apply, footer->button(QDialogButtonBox::Close)})
        button->setAutoDefault(false);
    layout->addWidget(footer);

    auto const item = [&] { return shelf->currentIndex() - 1; };
    auto const currentPreset = [&]() -> CameraMovePreset const* {
        int const i = item();
        return i >= 0 && i < m_cameraMovePresets.size() ? &m_cameraMovePresets[i] : nullptr;
    };
    auto const render = [&](QVector<BoardCameraKey> const& keys, int local) {
        BoardProject snapshot = view;
        snapshot.shots[0].panels[0].camera = keys;
        BoardRender compositor(snapshot);
        return compositor.frame(local, pixels, Qt::transparent, false, false);
    };
    int sampledVersion = -1, sampledFrame = -1;
    quint64 sampledSerial = 0;
    bool goodAfter = false;
    QString flash;
    auto const refresh = [&] {
        bool const live = stillCurrent();
        auto const* preset = currentPreset();
        bool const enough = live && artwork && hold <= BoardCamera::maxMoveFrames;
        bool const compatible = enough && preset && preset->move.length == hold && preset->move.size == format
            && preset->move.fps == fps;
        quint64 const serial = compatible ? preset->serial : 0;
        int const at = probe->value() - 1;
        if (sampledVersion != int(enough) || sampledFrame != at || sampledSerial != serial) {
            sampledVersion = int(enough);
            sampledFrame = at;
            sampledSerial = serial;
            auto const left = enough ? render(view.shots[0].panels[0].camera, at) : QImage();
            if (left.isNull())
                before->setText(tr("Preview unavailable"));
            else
                before->setPixmap(QPixmap::fromImage(left));
            auto const right = compatible ? render(preset->move.keys, at) : QImage();
            goodAfter = !left.isNull() && !right.isNull();
            if (right.isNull())
                after->setText(preset ? tr("Preview unavailable") : tr("Choose a move"));
            else
                after->setPixmap(QPixmap::fromImage(right));
        }

        QString const word = label->text().trimmed();
        bool const duplicate = std::any_of(m_cameraMovePresets.cbegin(), m_cameraMovePresets.cend(),
            [&](auto const& p) { return p.name.compare(word, Qt::CaseInsensitive) == 0; });
        bool const full = m_cameraMovePresets.size() >= shelfCapacity;
        label->setEnabled(live && frozen && !full);
        take->setEnabled(label->isEnabled() && !word.isEmpty() && !duplicate);
        remove->setEnabled(live && preset);
        shelf->setEnabled(live);
        probe->setEnabled(enough);
        QString reason;
        if (!live)
            reason = tr("The target, editor, playback or history changed. Close and choose the exact panel again.");
        else if (preset) {
            reason = m_document.cameraMoveBlock(address.first, address.second, preset->move);
            if (reason.isEmpty() && !goodAfter)
                reason = tr("This target needs bounded self-contained artwork for a verified preview.");
        }
        apply->setEnabled(live && preset && reason.isEmpty() && goodAfter);
        if (preset) {
            QStringList keys;
            for (auto const& key : preset->move.keys)
                keys.append(number(key.frame + 1));
            detail->setText(tr("%1 · keyframes %2").arg(preset->origin, keys.join(QStringLiteral(", "))));
        } else {
            detail->setText(tr("Session only. The sample does not seek or start playback."));
        }
        if (reason.isEmpty()) {
            if (duplicate)
                reason = tr("That name is already on this shelf.");
            else if (preset)
                reason = tr("Apply adds only these camera keys in one Undo. Artwork, sound and the cut stay in place.");
            else if (full)
                reason = tr("Remove a move before capturing another.");
            else if (!captureIssue.isEmpty())
                reason = captureIssue;
            else
                reason = tr("Name and capture this panel's complete authored move, or choose a saved one.");
        }
        status->setText(flash.isEmpty() || !live ? reason : flash + QLatin1Char(' ') + reason);
    };
    auto const fillShelf = [&](int index) {
        QSignalBlocker const holdSignals(shelf);
        shelf->clear();
        shelf->addItem(tr("Choose a saved motion"));
        for (auto const& p : std::as_const(m_cameraMovePresets))
            shelf->addItem(p.name);
        shelf->setCurrentIndex(index);
        refresh();
    };
    auto const invalidate = [&] { stale = true; refresh(); };
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(history, &QUndoStack::indexChanged, &dialog, invalidate);
    connect(history, &QUndoStack::cleanChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int at) { if (at != frame) invalidate(); });
    connect(footer, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(label, &QLineEdit::textChanged, &dialog, [&] { flash.clear(); refresh(); });
    connect(shelf, &QComboBox::currentIndexChanged, &dialog, [&] { flash.clear(); refresh(); });
    connect(probe, &QSpinBox::valueChanged, &dialog, refresh);
    connect(take, &QPushButton::clicked, &dialog, [&] {
        refresh();
        if (!take->isEnabled() || !frozen)
            return;
        m_cameraMovePresets.append({label->text().trimmed(), tr("Captured at %1").arg(ordinal),
                                    *frozen, ++m_nextCameraMove});
        label->clear();
        flash = tr("Move captured without changing the board.");
        fillShelf(int(m_cameraMovePresets.size()));
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (stillCurrent() && currentPreset()) {
            m_cameraMovePresets.removeAt(item());
            flash = tr("Temporary move removed.");
            fillShelf(0);
        }
    });
    std::optional<BoardCameraMove> requested;
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        refresh();
        auto const* preset = currentPreset();
        if (!apply->isEnabled() || !preset)
            return;
        requested = preset->move;
        dialog.accept();
    });

    fillShelf(0);
    QSize const room = screen()->availableGeometry().size() - QSize(24, 34);
    dialog.resize(QSize(514, 372).boundedTo(room));
    shelf->setFocus(Qt::OtherFocusReason);
    if (dialog.exec() != QDialog::Accepted || !requested)
        return;
    if (!stillCurrent()) {
        message(tr("The target or its editor changed. No camera keys were added."));
        return;
    }
    if (m_document.applyCameraMove(address.first, address.second, *requested))
        message(tr("Camera move applied in one Undo. Artwork, timing and sound were not copied."));
    else
        message(tr("The camera move was not applied. Review the target and its history again."));
}
