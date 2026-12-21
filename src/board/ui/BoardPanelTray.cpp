// Eclipse - keep editable panel pickups in the current Storyboard window.
#include "board/ui/BoardWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <functional>
#include <utility>

#include "animation/ui/window/ElidedLabel.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardDockTitle.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"
#include "board/ui/export/BoardRender.h"

namespace {
constexpr qsizetype traySlots = 8;
constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 trayBudget = 96 * MiB;

QString escapedHelp(QString const& text)
{
    return QStringLiteral("<span style=\"white-space: pre-wrap\">%1</span>").arg(text.toHtmlEscaped());
}

QString panelLabel(BoardProject const& board, QPair<int, int> address)
{
    auto const& shot = board.shots[address.first];
    auto const& panel = shot.panels[address.second];
    QLocale const locale;
    return BoardWindow::tr("Scene %1 / Panel %2: %3 / %4 | %5")
        .arg(locale.toString(address.first + 1), locale.toString(address.second + 1), shot.name,
             panel.name.isEmpty() ? BoardWindow::tr("Unnamed") : panel.name, board.title.isEmpty() ? board.name : board.title);
}

QLabel* detail(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
class ArtworkImage final : public QLabel {
public:
    ArtworkImage(QImage image, QWidget* parent) : QLabel(parent), m_image(std::move(image))
    {
        setAlignment(Qt::AlignCenter);
        setFrameShape(QFrame::StyledPanel);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        fitImage();
    }
    QSize sizeHint() const override { return {248, 162}; }
    QSize minimumSizeHint() const override { return {96, 70}; }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        fitImage();
    }

private:
    void fitImage()
    {
        QSize const available = (contentsRect().size() - QSize(6, 6)).expandedTo(QSize(1, 1));
        setPixmap(QPixmap::fromImage(m_image.scaled(available, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    }

    QImage m_image;
};

QImage renderArtwork(BoardProject const& board, BoardPanel const& target, QVector<BoardLayer> const& art, int local)
{
    BoardProject isolated;
    isolated.width = board.width;
    isolated.height = board.height;
    isolated.fps = board.fps;
    BoardPanel frame;
    frame.length = target.length;
    frame.camera = target.camera;
    frame.layers = art;
    BoardShot shot;
    shot.panels.append(std::move(frame));
    isolated.shots.append(std::move(shot));
    QSize const pixels = QSize(board.width, board.height).scaled(QSize(320, 204), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    return BoardRender(isolated).frame(local, pixels, QColor(238, 238, 238), false, false);
}

bool reviewArtwork(QDialog& tray, BoardDocument& document, BoardPlayback& playback, QListWidget& rows,
                   BoardPanel const& target, BoardPanel const& pickup, QString const& targetName, QString const& pickupName,
                   int frame, int start, std::function<QString()> const& ownerProblem)
{
    auto const& board = document.project();
    int const local = frame - start;
    if (local < 0 || local >= target.length)
        return false;
    QImage current = renderArtwork(board, target, target.layers, local);
    QImage alternate = renderArtwork(board, target, pickup.layers, local);

    QDialog dialog(&tray);
    dialog.setObjectName(QStringLiteral("BoardTrayArtworkDialog"));
    dialog.setWindowTitle(BoardWindow::tr("Audition Panel Artwork"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto const line = [&](QString const& name, QString const& text) {
        auto* const label = new ElidedLabel(&dialog);
        label->setObjectName(name);
        label->setTextFormat(Qt::PlainText);
        label->setWidthMode(ElidedLabel::WidthMode::Readout);
        label->setFullText(text, escapedHelp(text));
        layout->addWidget(label);
    };
    line(QStringLiteral("BoardTrayArtworkTarget"), BoardWindow::tr("Target: %1").arg(targetName));
    line(QStringLiteral("BoardTrayArtworkSource"), BoardWindow::tr("Pickup: %1").arg(pickupName));
    QLocale const locale;
    layout->addWidget(detail(BoardWindow::tr("Project frame %1, panel frame %2 of %3. Both previews use the target camera at this frame.")
        .arg(locale.toString(BoardFrameNumbers::display(board.startFrame, frame)),
             locale.toString(local + 1), locale.toString(target.length)), &dialog));

    auto* const pair = new QHBoxLayout;
    bool const shown = !current.isNull() && !alternate.isNull();
    if (shown) {
        auto const picture = [&](QImage image, QString const& name, QString const& caption) {
            auto* const column = new QVBoxLayout;
            column->addWidget(detail(caption, &dialog));
            auto* const view = new ArtworkImage(std::move(image), &dialog);
            view->setObjectName(name);
            view->setAccessibleName(caption);
            column->addWidget(view, 1);
            pair->addLayout(column, 1);
        };
        picture(std::move(current), QStringLiteral("BoardTrayArtworkCurrent"),
                BoardWindow::tr("Current artwork (%1 layers)").arg(target.layers.size()));
        picture(std::move(alternate), QStringLiteral("BoardTrayArtworkAlternate"),
                BoardWindow::tr("Picked artwork (%1 layers)").arg(pickup.layers.size()));
    }
    layout->addLayout(pair, 1);
    layout->addWidget(detail(BoardWindow::tr("This replaces all artwork layers in the target, including hidden layers. The cut, camera, captions, soundtrack and manual review mark stay in place. Keeping the mark does not review the new artwork. It can be undone in one step."), &dialog));
    auto* const notice = detail({}, &dialog);
    notice->setObjectName(QStringLiteral("BoardTrayArtworkNotice"));
    layout->addWidget(notice);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(BoardWindow::tr("Replace Panel Artwork"), QDialogButtonBox::DestructiveRole);
    apply->setObjectName(QStringLiteral("BoardTrayArtworkReplace"));
    auto* const cancel = buttons->button(QDialogButtonBox::Cancel);
    apply->setAutoDefault(false);
    cancel->setAutoDefault(false);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool stale = false;
    auto const refresh = [&] {
        QString issue = stale ? BoardWindow::tr("The board or target changed. Close this audition and reopen the tray.") : ownerProblem();
        if (issue.isEmpty() && !shown)
            issue = BoardWindow::tr("Both artwork previews could not be rendered. Nothing will be replaced.");
        notice->setText(issue);
        apply->setEnabled(issue.isEmpty());
    };
    auto const invalidate = [&] { stale = true; refresh(); };
    QObject::connect(&document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    QObject::connect(&document, &BoardDocument::projectChanged, &dialog, invalidate);
    QObject::connect(&document, &BoardDocument::panelReviewStatusChanged, &dialog, invalidate);
    QObject::connect(&playback, &BoardPlayback::playingChanged, &dialog, invalidate);
    QObject::connect(&playback, &BoardPlayback::frameChanged, &dialog, [&, frame](int now) {
        if (now != frame)
            invalidate();
    });
    QObject::connect(&rows, &QListWidget::itemSelectionChanged, &dialog, invalidate);
    QObject::connect(apply, &QPushButton::clicked, &dialog, [&] {
        refresh();
        if (apply->isEnabled())
            dialog.accept();
    });
    refresh();
    dialog.resize(QSize(600, 444).boundedTo(tray.screen()->availableGeometry().size() - QSize(24, 32)));
    cancel->setFocus(Qt::OtherFocusReason);
    return dialog.exec() == QDialog::Accepted && !stale && shown && ownerProblem().isEmpty();
}

} // namespace

void BoardWindow::buildPanelTrayControls()
{
    for (auto* const dock : {m_timelineDock, m_thumbnailDock}) {
        auto* const title = qobject_cast<BoardDockTitle*>(dock->titleBarWidget());
        if (!title)
            continue;
        auto* const button = new QToolButton(title);
        button->setObjectName(QStringLiteral("BoardPanelTrayButton"));
        button->setText(tr("Tray"));
        button->setAccessibleName(tr("Panel Tray"));
        button->setToolTip(tr("Panel Tray: pick up or insert a panel, or audition picked artwork."));
        button->setAutoRaise(true);
        // A pointer click must not accept a pending Inspector field before the check.
        button->setFocusPolicy(Qt::TabFocus);
        button->setStyleSheet(QStringLiteral("QToolButton { padding: 0px 4px; }"));
        title->addLeadingControl(*button);
        if (dock == m_thumbnailDock) {
            // The floating card window needs its original compact title width.
            // The Timeline is still an entry point even when this pane floats.
            auto const showDocked = [button](bool floating) { button->setVisible(!floating); };
            connect(dock, &QDockWidget::topLevelChanged, button, showDocked);
            showDocked(dock->isFloating());
        }
        connect(button, &QToolButton::clicked, this, [this, button] { showPanelTray(*button); });
    }
    connect(&m_document, &BoardDocument::projectAboutToReset, this, [this] { ++m_panelTrayProjectSession; });
}

QString BoardWindow::panelTrayEditBlock(bool artworkHistory) const
{
    if (m_playback->playing())
        return artworkHistory ? tr("Pause playback before undoing or redoing the artwork replacement.")
                              : tr("Pause playback before opening the Panel Tray.");
    if (m_stage->canvas()->textEntryActive())
        return artworkHistory ? tr("Use Go to Stage to finish or cancel the text before changing the artwork replacement.")
                              : tr("Use Go to Stage to finish or cancel the text before using the Panel Tray.");
    if (m_captions->hasUncommittedPanelEdit())
        return artworkHistory ? tr("Finish or cancel the pending panel name or duration before changing the artwork replacement.")
                              : tr("Finish or cancel the pending panel name or duration before using the Panel Tray.");
    auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    if (caption && m_captions->isAncestorOf(caption))
        return artworkHistory ? tr("Leave the caption field before changing the artwork replacement.")
                              : tr("Leave the caption field before using the Panel Tray so unfinished input stays in its editor.");
    if (m_stage->canvas()->planeInputActive())
        return artworkHistory ? tr("Finish or cancel the drawing gesture before changing the artwork replacement.")
                              : tr("Finish or cancel the drawing gesture before using the Panel Tray.");
    return {};
}

void BoardWindow::showPanelTray(QWidget& source)
{
    if (m_usingPanelTray)
        return;
    if (QString const blocked = panelTrayEditBlock(); !blocked.isEmpty()) {
        statusBar()->showMessage(blocked, 5500);
        QToolTip::showText(source.mapToGlobal(QPoint(0, source.height())), blocked, &source);
        return;
    }
    QScopedValueRollback const opening(m_usingPanelTray, true);
    auto const address = m_selected;
    auto const* current = m_document.panel(address.first, address.second);
    int const start = m_timeline->panelStart(address.first, address.second);
    int const frame = m_timeline->frame();
    auto const* span = m_timeline->spanAt(frame);
    bool const hasTarget = current && start >= 0 && span && address == qMakePair(span->shot, span->panel)
        && !m_document.path().isEmpty();
    QString const path = m_document.path(), pack = m_document.packPath();
    QSize const format(m_document.project().width, m_document.project().height);
    double const fps = m_document.project().fps;
    QString const identity = hasTarget ? panelLabel(m_document.project(), address) : QString();
    bool stale = false;
    auto const live = [&] {
        return hasTarget && !stale && m_selected == address && frame == m_timeline->frame()
            && path == m_document.path() && pack == m_document.packPath();
    };
    QString const targetChanged = tr("The board or target changed. Reopen the Panel Tray on the selected panel.");
    QString const noTarget = tr("Open a board and select a panel to pick it up or choose an insertion point.");
    QString captureIssue;
    qint64 const weight = hasTarget ? BoardDocument::panelPickupWeight(*current) : -1;
    if (!hasTarget)
        captureIssue = noTarget;
    else if (address.first > 0 && address.second == 0
             && qMin(current->length, m_document.project().shots[address.first].dissolve) > 1)
        captureIssue = tr("This panel starts with a dissolve that uses the previous scene. Pick up a panel without an incoming dissolve.");
    else if (!BoardDocument::canPickUpPanel(*current))
        captureIssue = tr("This panel has linked or unsupported art. The tray only accepts self-contained editable panels.");
    else if (weight < 0)
        captureIssue = tr("This panel is too large for the temporary tray.");

    QDialog dialog(source.window());
    dialog.setObjectName(QStringLiteral("BoardPanelTrayDialog"));
    dialog.setWindowTitle(tr("Panel Tray"));
    auto* const page = new QVBoxLayout(&dialog);
    page->addWidget(detail(tr("Pick up editable art, captions, camera and duration, without audio or dissolves. Pickups are temporary: they stay in this window, not in a project."), &dialog));
    auto* const target = new ElidedLabel(&dialog);
    target->setObjectName(QStringLiteral("BoardTrayTarget"));
    target->setTextFormat(Qt::PlainText);
    target->setWidthMode(ElidedLabel::WidthMode::Readout);
    auto* const pick = new QPushButton(tr("Pick Up This Panel"), &dialog);
    pick->setObjectName(QStringLiteral("BoardTrayPick"));
    pick->setAutoDefault(false);
    auto* const top = new QHBoxLayout;
    top->addWidget(target, 1);
    top->addWidget(pick);
    page->addLayout(top);
    auto* const captureHelp = detail({}, &dialog);
    captureHelp->setObjectName(QStringLiteral("BoardTrayPickHelp"));
    page->addWidget(captureHelp);

    auto* const items = new QListWidget(&dialog);
    items->setObjectName(QStringLiteral("BoardTrayList"));
    items->setAccessibleName(tr("Picked-up panels"));
    items->setTextElideMode(Qt::ElideRight);
    items->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    items->setUniformItemSizes(true);
    items->setMinimumHeight(75);
    auto* const photo = new QLabel(tr("Pick up a panel"), &dialog);
    photo->setObjectName(QStringLiteral("BoardTrayImage"));
    photo->setTextFormat(Qt::PlainText);
    photo->setAccessibleName(tr("Picked-up panel's first frame through its camera"));
    photo->setAlignment(Qt::AlignCenter);
    photo->setMinimumSize(160, 100);
    photo->setWordWrap(true);
    auto* const middle = new QHBoxLayout;
    middle->addWidget(items, 1);
    middle->addWidget(photo);
    page->addLayout(middle, 1);
    auto* const placement = new QComboBox(&dialog);
    placement->setObjectName(QStringLiteral("BoardTrayPlacement"));
    placement->setAccessibleName(tr("Position relative to the selected target panel"));
    placement->addItems({tr("After selected panel"), tr("Before selected panel")});
    auto* const remove = new QPushButton(tr("Remove From Tray"), &dialog);
    remove->setObjectName(QStringLiteral("BoardTrayRemove"));
    remove->setAutoDefault(false);
    auto* const controls = new QHBoxLayout;
    auto* const audition = new QPushButton(tr("Audition Artwork..."), &dialog);
    audition->setObjectName(QStringLiteral("BoardTrayAuditionArtwork"));
    audition->setAutoDefault(false);
    audition->setToolTip(tr("Compare the chosen pickup and the selected panel at the target camera, without inserting a panel."));
    audition->setAccessibleDescription(audition->toolTip());
    controls->addWidget(placement);
    controls->addStretch(1);
    controls->addWidget(audition);
    controls->addWidget(remove);
    page->addLayout(controls);
    auto* const artworkHelp = detail({}, &dialog);
    artworkHelp->setObjectName(QStringLiteral("BoardTrayArtworkHelp"));
    artworkHelp->hide();
    page->addWidget(artworkHelp);
    auto* const message = detail({}, &dialog);
    message->setObjectName(QStringLiteral("BoardTrayInsertHelp"));
    page->addWidget(message);
    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const insert = footer->addButton(tr("Insert New Panel"), QDialogButtonBox::ApplyRole);
    insert->setObjectName(QStringLiteral("BoardTrayInsert"));
    insert->setAutoDefault(false);
    footer->button(QDialogButtonBox::Close)->setAutoDefault(false);
    QWidget::setTabOrder(footer->button(QDialogButtonBox::Close), audition);
    page->addWidget(footer);
    connect(footer, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    QLocale const locale;
    auto const rowInfo = [&](TrayPanel const& entry) {
        return tr("%1 frames, %2 x %3 at %4 fps; %5 layer(s), %6 camera key(s).")
            .arg(locale.toString(entry.panel.length), locale.toString(entry.format.width()), locale.toString(entry.format.height()),
                 locale.toString(entry.fps, 'g', QLocale::FloatingPointShortest),
                 locale.toString(entry.panel.layers.size()), locale.toString(entry.panel.camera.size()));
    };
    auto const addBlock = [&]() -> QString {
        if (stale || (hasTarget && !live()))
            return targetChanged;
        if (!captureIssue.isEmpty())
            return captureIssue;
        if (QString const active = panelTrayEditBlock(); !active.isEmpty())
            return active;
        qint64 used = 0;
        for (auto const& entry : std::as_const(m_panelTray))
            used += entry.weight;
        if (m_panelTray.size() >= traySlots || used + weight > trayBudget)
            return tr("The tray is full. Remove a pickup to make room.");
        return {};
    };
    auto const insertionBlock = [&](TrayPanel const& entry, bool after) -> QString {
        if (!live())
            return stale || hasTarget ? targetChanged : noTarget;
        if (QString const active = panelTrayEditBlock(); !active.isEmpty())
            return active;
        if (entry.format != format || entry.fps != fps)
            return tr("Match the pickup's camera size and frame rate before inserting it. %1").arg(rowInfo(entry));
        return m_document.panelCopyInsertionBlock(address.first, address.second, after, entry.panel);
    };
    auto const selectedRow = [&] {
        // Native focus may position the list cursor without choosing an item.
        auto const selection = items->selectedItems();
        return selection.size() == 1 ? items->row(selection.first()) : -1;
    };
    auto const artworkOwnerBlock = [&](quint64 serial) -> QString {
        if (!live())
            return stale || hasTarget ? targetChanged : noTarget;
        if (QString const active = panelTrayEditBlock(); !active.isEmpty())
            return active;
        int const row = selectedRow();
        if (row < 0 || row >= m_panelTray.size() || m_panelTray[row].serial != serial)
            return tr("The pickup selection changed. Choose the artwork again.");
        auto const& entry = m_panelTray[row];
        if (entry.projectSession != m_panelTrayProjectSession || entry.projectPath != path || entry.packPath != pack)
            return tr("Artwork replacement uses a pickup from this open board session. Insert New Panel is still separate.");
        auto const& project = m_document.project();
        auto const* now = m_timeline->spanAt(frame);
        if (!now || address != qMakePair(now->shot, now->panel) || now->start != start
            || format != QSize(project.width, project.height) || fps != project.fps)
            return targetChanged;
        if (entry.format != format || entry.fps != fps)
            return tr("Artwork replacement requires the same camera size and frame rate as the pickup.");
        return {};
    };
    auto const reportArtwork = [&](QString const& text) {
        artworkHelp->setText(text);
        artworkHelp->setVisible(!text.isEmpty());
    };
    auto const refresh = [&] {
        QString const who = live() ? tr("Selected panel: %1").arg(identity) : stale || hasTarget ? targetChanged : noTarget;
        target->setFullText(who, escapedHelp(who));
        QString const pickupBlock = addBlock();
        captureHelp->setText(pickupBlock.isEmpty() ? tr("%1 of %2 pickups in this window.")
            .arg(locale.toString(m_panelTray.size()), locale.toString(traySlots)) : pickupBlock);
        pick->setEnabled(pickupBlock.isEmpty());
        int const row = selectedRow();
        bool const selected = row >= 0 && row < m_panelTray.size();
        remove->setEnabled(selected);
        audition->setEnabled(selected && live());
        placement->setEnabled(selected && live());
        if (!selected) {
            photo->setText(tr("Pick up or choose a panel"));
            photo->setAccessibleDescription({});
            message->setText(tr("Pick up the current panel or choose one from the tray. Nothing is inserted until you confirm."));
            insert->setEnabled(false);
            return;
        }
        auto const& entry = m_panelTray[row];
        photo->setPixmap(QPixmap::fromImage(entry.preview));
        photo->setAccessibleDescription(rowInfo(entry));
        bool const after = placement->currentIndex() == 0;
        QString const blocked = insertionBlock(entry, after);
        insert->setEnabled(blocked.isEmpty());
        if (!blocked.isEmpty()) {
            message->setText(blocked);
            return;
        }
        auto const first = qint64(start) + (after ? m_document.panel(address.first, address.second)->length : 0);
        message->setText(tr("Insert at project frame %1 and add %2 frames. Later panels move; the destination soundtrack is not moved and no source audio is copied.")
            .arg(locale.toString(BoardFrameNumbers::display(m_document.project().startFrame, first)), locale.toString(entry.panel.length)));
    };
    auto const populate = [&](int selected) {
        reportArtwork({});
        QSignalBlocker const block(items);
        items->clear();
        for (auto const& entry : std::as_const(m_panelTray)) {
            QString const title = tr("%1. %2").arg(locale.toString(entry.serial), entry.identity);
            auto* const item = new QListWidgetItem(title, items);
            QString const help = title + QLatin1Char('\n') + rowInfo(entry) + QLatin1Char('\n') + entry.state;
            item->setToolTip(escapedHelp(help));
            item->setData(Qt::AccessibleTextRole, title);
            item->setData(Qt::AccessibleDescriptionRole, rowInfo(entry) + QLatin1Char(' ') + entry.state);
        }
        items->setCurrentRow(selected, QItemSelectionModel::ClearAndSelect);
        refresh();
    };
    auto const invalidate = [&] { stale = true; refresh(); };
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int now) {
        if (frame != now)
            invalidate();
    });
    connect(items, &QListWidget::itemSelectionChanged, &dialog, [&] { reportArtwork({}); refresh(); });
    connect(placement, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(pick, &QPushButton::clicked, &dialog, [&] {
        if (!addBlock().isEmpty()) {
            refresh();
            return;
        }
        auto const& board = m_document.project();
        QSize const pixels = format.scaled(QSize(158, 99), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
        QImage preview = BoardRender(board).frame(start, pixels, QColor(238, 238, 238), false, false);
        if (preview.isNull()) {
            captureHelp->setText(tr("Couldn't show this panel's artwork. Nothing was picked up."));
            return;
        }
        auto data = *m_document.panel(address.first, address.second);
        data.reviewNote.clear();
        data.reviewCues.clear();
        QString const where = tr("Original project frames %1 to %2. %3")
            .arg(locale.toString(BoardFrameNumbers::display(board.startFrame, start)),
                 locale.toString(BoardFrameNumbers::display(board.startFrame, qint64(start) + data.length - 1)),
                 m_document.undoStack()->isClean() ? tr("Captured from the open board.")
                    : tr("Includes edits that had not been saved at pickup."));
        m_panelTray.append({data, identity, where, format, fps, weight, ++m_nextTraySerial, m_panelTrayProjectSession, path, pack, std::move(preview)});
        populate(int(m_panelTray.size()) - 1);
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        int const row = selectedRow();
        if (row >= 0 && row < m_panelTray.size()) {
            m_panelTray.removeAt(row);
            populate(-1);
        }
    });
    connect(insert, &QPushButton::clicked, &dialog, [&] {
        int const row = selectedRow();
        if (row >= 0 && row < m_panelTray.size() && insertionBlock(m_panelTray[row], placement->currentIndex() == 0).isEmpty())
            dialog.accept();
        else
            refresh();
    });

    quint64 artworkSerial = 0;
    connect(audition, &QPushButton::clicked, &dialog, [&] {
        reportArtwork({});
        int const row = selectedRow();
        if (row < 0 || row >= m_panelTray.size())
            return;
        quint64 const serial = m_panelTray[row].serial;
        auto const ownerIssue = [&] { return artworkOwnerBlock(serial); };
        if (QString const blocked = ownerIssue(); !blocked.isEmpty()) {
            reportArtwork(blocked);
            return;
        }
        auto const& entry = m_panelTray[row];
        if (QString const blocked = m_document.panelArtworkReplacementBlock(address.first, address.second, entry.panel);
            !blocked.isEmpty()) {
            reportArtwork(blocked);
            return;
        }
        auto const* selected = m_document.panel(address.first, address.second);
        if (!selected)
            return;
        auto const target = *selected;
        auto const pickup = entry.panel;
        QString const title = tr("%1. %2").arg(locale.toString(serial), entry.identity);
        if (reviewArtwork(dialog, m_document, *m_playback, *items, target, pickup, identity, title, frame, start, ownerIssue)) {
            artworkSerial = serial;
            dialog.accept();
        } else if (dialog.isVisible() && QApplication::activeModalWidget() == &dialog) {
            dialog.activateWindow();
            (audition->isEnabled() ? audition : footer->button(QDialogButtonBox::Close))->setFocus(Qt::OtherFocusReason);
        }
    });

    populate(-1);
    dialog.resize(QSize(542, 432).boundedTo(source.screen()->availableGeometry().size() - QSize(24, 32)));
    (m_panelTray.isEmpty() && pick->isEnabled() ? static_cast<QWidget*>(pick) : items)->setFocus(Qt::OtherFocusReason);
    if (dialog.exec() != QDialog::Accepted)
        return;
    int const row = selectedRow();
    if (artworkSerial) {
        if (QString const blocked = artworkOwnerBlock(artworkSerial); !blocked.isEmpty()) {
            statusBar()->showMessage(blocked, 5500);
            return;
        }
        QString error;
        if (!m_document.replacePanelArtwork(address.first, address.second, m_panelTray[row].panel, &error)) {
            statusBar()->showMessage(error, 6500);
            return;
        }
        if (source.isVisible() && source.isEnabled() && !QApplication::activeModalWidget()) {
            source.window()->activateWindow();
            source.setFocus(Qt::OtherFocusReason);
        }
        statusBar()->showMessage(tr("Replaced panel artwork without moving the cut. The pickup is still in the tray."), 5000);
        return;
    }
    bool const after = placement->currentIndex() == 0;
    if (row < 0 || row >= m_panelTray.size())
        return;
    if (QString const blocked = insertionBlock(m_panelTray[row], after); !blocked.isEmpty()) {
        statusBar()->showMessage(blocked, 5500);
        return;
    }
    QString error;
    int const added = m_document.insertPanelCopy(address.first, address.second, after, m_panelTray[row].panel, &error);
    if (added < 0) {
        statusBar()->showMessage(error, 6500);
        return;
    }
    selectPanel(address.first, added);
    statusBar()->showMessage(tr("Inserted a new editable panel. The pickup is still in the tray."), 4500);
}
