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
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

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
constexpr qint64 panelBudget = 32 * MiB;
constexpr qint64 trayBudget = 96 * MiB;

// Use a conservative in-memory charge, not encoded image size, before retaining or rendering a pickup.
qint64 pickupWeight(BoardPanel const& panel)
{
    if (panel.layers.size() > 48)
        return -1;
    qint64 remaining = panelBudget;
    auto const take = [&](qsizetype count, qint64 unit) {
        if (count < 0 || count > remaining / unit)
            return false;
        remaining -= count * unit;
        return true;
    };
    auto const string = [&](QString const& value) { return take(value.size(), sizeof(QChar)); };
    auto const line = [&](Stroke const& stroke) {
        return take(stroke.points.size(), sizeof(StrokePoint)) && take(stroke.thickness.size(), sizeof(ThicknessPoint))
            && string(stroke.label);
    };
    if (!string(panel.name) || !take(panel.layers.size(), sizeof(BoardLayer))
        || !take(panel.camera.size(), sizeof(BoardCameraKey)) || !take(panel.captions.size(), sizeof(Storyboard::Caption)))
        return -1;
    for (auto const& caption : panel.captions)
        if (!string(caption.field) || !string(caption.text))
            return -1;
    for (auto const& layer : panel.layers) {
        auto const& art = layer.drawing;
        if (!string(layer.name) || !string(art.name) || !string(art.set) || !string(art.scanInfo)
            || !take(art.rig.size(), sizeof(QPointF)) || !take(art.pictures.size(), sizeof(Picture)))
            return -1;
        for (auto const& picture : art.pictures) {
            if (!take(picture.image.sizeInBytes(), 1) || !string(picture.file) || !string(picture.label)
                || !string(picture.colourSpace) || !take(picture.clip.size(), sizeof(QPolygonF)))
                return -1;
            for (auto const& polygon : picture.clip)
                if (!take(polygon.size(), sizeof(QPointF)))
                    return -1;
        }
        for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
            auto const& strokes = art.strokesOf(sheet);
            auto const& fills = art.fillsOf(sheet);
            if (!take(strokes.size(), sizeof(Stroke)) || !take(fills.size(), sizeof(Fill)))
                return -1;
            for (auto const& stroke : strokes)
                if (!line(stroke))
                    return -1;
            for (auto const& fill : fills) {
                if (!string(fill.label) || !string(fill.text) || !string(fill.textFont)
                    || !take(fill.outlines.size(), sizeof(QPolygonF)) || !take(fill.contours.size(), sizeof(Stroke)))
                    return -1;
                for (auto const& polygon : fill.outlines)
                    if (!take(polygon.size(), sizeof(QPointF)))
                        return -1;
                for (auto const& contour : fill.contours)
                    if (!line(contour))
                        return -1;
            }
        }
    }
    return panelBudget - remaining;
}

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
        button->setToolTip(tr("Panel Tray: pick up or insert an editable panel"));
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
}

QString BoardWindow::panelTrayEditBlock() const
{
    if (m_playback->playing())
        return tr("Pause playback before opening the Panel Tray.");
    if (m_stage->canvas()->textEntryActive())
        return tr("Use Go to Stage to finish or cancel the text before using the Panel Tray.");
    if (m_captions->hasUncommittedPanelEdit())
        return tr("Finish or cancel the pending panel name or duration before using the Panel Tray.");
    auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    if (caption && m_captions->isAncestorOf(caption))
        return tr("Leave the caption field before using the Panel Tray so unfinished input stays in its editor.");
    if (m_stage->canvas()->planeInputActive())
        return tr("Finish or cancel the drawing gesture before using the Panel Tray.");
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
    qint64 const weight = hasTarget ? pickupWeight(*current) : -1;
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
    controls->addWidget(placement);
    controls->addStretch(1);
    controls->addWidget(remove);
    page->addLayout(controls);
    auto* const message = detail({}, &dialog);
    message->setObjectName(QStringLiteral("BoardTrayInsertHelp"));
    page->addWidget(message);
    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const insert = footer->addButton(tr("Insert New Panel"), QDialogButtonBox::ApplyRole);
    insert->setObjectName(QStringLiteral("BoardTrayInsert"));
    insert->setAutoDefault(false);
    footer->button(QDialogButtonBox::Close)->setAutoDefault(false);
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
    connect(items, &QListWidget::itemSelectionChanged, &dialog, refresh);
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
        auto const& data = *m_document.panel(address.first, address.second);
        QString const where = tr("Original project frames %1 to %2. %3")
            .arg(locale.toString(BoardFrameNumbers::display(board.startFrame, start)),
                 locale.toString(BoardFrameNumbers::display(board.startFrame, qint64(start) + data.length - 1)),
                 m_document.undoStack()->isClean() ? tr("Captured from the open board.")
                    : tr("Includes edits that had not been saved at pickup."));
        m_panelTray.append({data, identity, where, format, fps, weight, ++m_nextTraySerial, std::move(preview)});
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

    populate(-1);
    dialog.resize(QSize(542, 432).boundedTo(source.screen()->availableGeometry().size() - QSize(24, 32)));
    (m_panelTray.isEmpty() && pick->isEnabled() ? static_cast<QWidget*>(pick) : items)->setFocus(Qt::OtherFocusReason);
    if (dialog.exec() != QDialog::Accepted)
        return;
    int const row = selectedRow();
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
