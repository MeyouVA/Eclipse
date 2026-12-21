// Eclipse - named, scene-session Playback Ranges in the Timeline's own Options.
#include "animation/ui/window/MainWindow.h"

#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScreen>
#include <QStatusBar>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <memory>
#include <optional>
#include <utility>

namespace {

constexpr int kMaxRanges = 32;
constexpr int kMaxName = 80;

struct NamedRange {
    int id = 0;
    QString name;
    int first = 1; // Inclusive, one-based fixed scene frames, never the live "end of scene" sentinel.
    int last = 1;

    bool fits(int count) const { return first >= 1 && first <= last && last <= count; }
};

struct RangeShelf {
    QString path;
    QList<NamedRange> ranges;
    quint64 revision = 0;
    int nextId = 1;

    void clear(QString const& currentPath)
    {
        path = currentPath;
        ranges.clear();
        ++revision;
    }
};

QLabel* plainLabel(QWidget* parent)
{
    auto* const label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString nameKey(QString const& name)
{
    return name.normalized(QString::NormalizationForm_C).toCaseFolded();
}

std::optional<NamedRange> editRange(QWidget& parent, QList<NamedRange> const& ranges, NamedRange value, int count)
{
    QDialog dialog(&parent);
    dialog.setObjectName(QStringLiteral("NamedPlaybackRangeEditor"));
    dialog.setWindowTitle(value.id == 0 ? MainWindow::tr("New Playback Range") : MainWindow::tr("Edit Playback Range"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const form = new QFormLayout;
    auto* const name = new QLineEdit(value.name, &dialog);
    name->setObjectName(QStringLiteral("NamedPlaybackRangeName"));
    name->setMaxLength(kMaxName);
    form->addRow(MainWindow::tr("&Name:"), name);
    auto const frameField = [&](char const* object, QString const& label, int number) {
        auto* const field = new QLineEdit(QString::number(number), &dialog);
        field->setObjectName(QLatin1String(object));
        field->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{1,10}")), field));
        form->addRow(label, field);
        return field;
    };
    auto* const first = frameField("NamedPlaybackRangeFirst", MainWindow::tr("&Start frame:"), value.first);
    auto* const last = frameField("NamedPlaybackRangeLast", MainWindow::tr("Sto&p frame:"), value.last);
    layout->addLayout(form);
    auto* const note = plainLabel(&dialog);
    layout->addWidget(note);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    auto* const save = buttons->button(QDialogButtonBox::Save);
    save->setObjectName(QStringLiteral("NamedPlaybackRangeSave"));
    auto const validate = [&] {
        value.name = name->text().trimmed();
        value.first = first->text().toInt();
        value.last = last->text().toInt();
        QString const key = nameKey(value.name);
        bool duplicate = false;
        for (NamedRange const& range : ranges)
            duplicate |= range.id != value.id && nameKey(range.name) == key;
        bool const valid = !value.name.isEmpty() && !duplicate && value.fits(count);
        save->setEnabled(valid);
        note->setText(value.name.isEmpty() ? MainWindow::tr("Enter a name.")
            : duplicate ? MainWindow::tr("That name is already in use.")
            : MainWindow::tr("Use inclusive scene frames from 1 to %1. Start cannot be after Stop.").arg(count));
    };
    for (auto* field : {name, first, last})
        QObject::connect(field, &QLineEdit::textChanged, &dialog, validate);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (save->isEnabled())
            dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    validate();
    name->setFocus();
    name->selectAll();
    dialog.resize(332, dialog.sizeHint().height());
    return dialog.exec() == QDialog::Accepted ? std::optional<NamedRange>(value) : std::nullopt;
}

void showPlaybackRanges(QWidget& parent, RangeShelf& shelf, std::function<QString()> const& ready,
                        std::function<void(int, int)> const& useRange, int count, int first, int last)
{
    QDialog dialog(&parent);
    dialog.setObjectName(QStringLiteral("NamedPlaybackRangesDialog"));
    dialog.setWindowTitle(MainWindow::tr("Playback Ranges"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const active = plainLabel(&dialog);
    active->setText(MainWindow::tr("Current playback: %1 to %2").arg(first).arg(last));
    layout->addWidget(active);
    auto* const instructions = plainLabel(&dialog);
    instructions->setText(MainWindow::tr("Keep up to %1 named ranges just for this scene session. Frames are inclusive and do not move with edits.").arg(kMaxRanges));
    layout->addWidget(instructions);

    auto* const tree = new QTreeWidget(&dialog);
    tree->setObjectName(QStringLiteral("NamedPlaybackRangeList"));
    tree->setAccessibleName(MainWindow::tr("Named playback ranges"));
    tree->setHeaderLabels({MainWindow::tr("Name"), MainWindow::tr("Start"), MainWindow::tr("Stop")});
    tree->setRootIsDecorated(false);
    tree->setItemsExpandable(false);
    tree->setUniformRowHeights(true);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(tree, 1);
    auto* const status = plainLabel(&dialog);
    status->setObjectName(QStringLiteral("NamedPlaybackRangeStatus"));
    layout->addWidget(status);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto const button = [&](QString const& label, char const* object) {
        auto* const command = buttons->addButton(label, QDialogButtonBox::ActionRole);
        command->setObjectName(QLatin1String(object));
        command->setAutoDefault(false);
        return command;
    };
    auto* const add = button(MainWindow::tr("New..."), "NamedPlaybackRangeNew");
    auto* const edit = button(MainWindow::tr("Edit..."), "NamedPlaybackRangeEdit");
    auto* const remove = button(MainWindow::tr("Remove"), "NamedPlaybackRangeRemove");
    auto* const use = button(MainWindow::tr("Use Range"), "NamedPlaybackRangeUse");
    use->setAccessibleDescription(MainWindow::tr("Set the playback bounds without moving the playhead or starting playback."));
    buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
    layout->addWidget(buttons);

    auto const indexOf = [&](int id) {
        for (qsizetype i = 0; i < shelf.ranges.size(); ++i)
            if (shelf.ranges[i].id == id)
                return i;
        return qsizetype(-1);
    };
    auto const selected = [&] {
        auto const* item = tree->currentItem();
        return item && item->isSelected() ? indexOf(item->data(0, Qt::UserRole).toInt()) : qsizetype(-1);
    };
    auto const update = [&] {
        qsizetype const index = selected();
        bool const chosen = index >= 0;
        bool const fits = chosen && shelf.ranges.at(index).fits(count);
        add->setEnabled(shelf.ranges.size() < kMaxRanges);
        edit->setEnabled(chosen);
        remove->setEnabled(chosen);
        use->setEnabled(fits);
        status->setText(chosen && !fits ? MainWindow::tr("This range is outside the scene. Edit it before using it.")
            : MainWindow::tr("Use Range changes Start and Stop only. Playback stays paused."));
    };
    auto const populate = [&](int select = 0) {
        tree->clear();
        for (NamedRange const& range : std::as_const(shelf.ranges)) {
            auto* const row = new QTreeWidgetItem(tree, {range.name, QString::number(range.first), QString::number(range.last)});
            row->setData(0, Qt::UserRole, range.id);
            row->setToolTip(0, QStringLiteral("<span>%1</span>").arg(range.name.toHtmlEscaped()));
            if (range.id == select)
                tree->setCurrentItem(row);
        }
        update();
    };
    auto const stillReady = [&] {
        QString const reason = ready();
        if (reason.isEmpty())
            return true;
        status->setText(reason);
        return false;
    };
    auto const enter = [&](bool existing) {
        qsizetype const index = selected();
        if (!stillReady() || (existing ? index < 0 : shelf.ranges.size() >= kMaxRanges))
            return;
        NamedRange const seed = existing ? shelf.ranges.at(index) : NamedRange{0, {}, first, last};
        auto result = editRange(dialog, shelf.ranges, seed, count);
        // Continue in the shelf after the nested editor gives up its native window focus.
        dialog.activateWindow();
        tree->setFocus(Qt::OtherFocusReason);
        if (!result || !stillReady())
            return;
        if (existing) {
            qsizetype const owner = indexOf(seed.id);
            if (owner < 0)
                return;
            shelf.ranges[owner] = *result;
        } else {
            result->id = shelf.nextId++;
            shelf.ranges.append(*result);
        }
        populate(result->id);
    };
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] { enter(false); });
    QObject::connect(edit, &QPushButton::clicked, &dialog, [&] { enter(true); });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        qsizetype const index = selected();
        if (stillReady() && index >= 0) {
            shelf.ranges.removeAt(index);
            populate();
        }
    });
    QObject::connect(use, &QPushButton::clicked, &dialog, [&] {
        qsizetype const index = selected();
        if (!stillReady() || index < 0)
            return;
        NamedRange const& range = shelf.ranges.at(index);
        if (range.fits(count)) {
            useRange(range.first, range.last);
            dialog.accept();
        }
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(tree, &QTreeWidget::itemSelectionChanged, &dialog, update);
    populate();
    tree->setFocus();
    dialog.resize(QSize(450, 314).boundedTo(parent.screen()->availableGeometry().size() - QSize(24, 32)));
    dialog.exec();
}

} // namespace

std::function<void(QMenu&)> MainWindow::createPlaybackRangesMenu(QDockWidget& dock)
{
    auto const shelf = std::make_shared<RangeShelf>();
    shelf->path = m_path;
    auto const clear = [this, shelf] { shelf->clear(m_path); };
    auto const syncPath = [this, shelf, clear] {
        if (shelf->path != m_path)
            clear();
    };
    connect(this, &QWidget::windowTitleChanged, &dock, syncPath);
    connect(m_document, &Document::resetDone, &dock, clear);
    auto const advance = [shelf] { ++shelf->revision; };
    connect(m_document, &Document::changed, &dock, advance);
    connect(m_document, &Document::levelChanged, &dock, advance);

    auto const blocked = [this] {
        if (m_playTimer.isActive() || m_shuttleTimer.isActive() || m_mini)
            return tr("Pause playback before using Playback Ranges.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the active Camera or Drawing text before using Playback Ranges.");
        auto const usingPlane = [this](Canvas const* view) {
            return view && view->document() == m_document && view->planeInputActive();
        };
        if (usingPlane(m_canvas) || usingPlane(drawingWindowView()))
            return tr("Finish the drawing gesture before using Playback Ranges.");
        if (m_document->insideSymbol() || editingTemplate())
            return tr("Return to the main scene to use its Playback Ranges.");
        return QString();
    };

    return [this, shelf, syncPath, blocked, host = QPointer<QDockWidget>(&dock)](QMenu& carrier) {
        syncPath();
        auto const revision = shelf->revision;
        int const count = m_document->scene().frameCount();
        int const first = m_playStart + 1, last = playStop() + 1, rawStop = m_playStop;
        auto const ready = [this, shelf, syncPath, blocked, revision, count, first, rawStop, host] {
            syncPath();
            if (QString const reason = blocked(); !reason.isEmpty())
                return reason;
            if (!host || !host->isVisible() || revision != shelf->revision || count != m_document->scene().frameCount()
                || first != m_playStart + 1 || rawStop != m_playStop)
                return tr("The scene or playback bounds changed. Reopen Playback Ranges.");
            return QString();
        };
        auto* const action = new QAction(tr("Playback Ranges..."), &carrier);
        action->setObjectName(QStringLiteral("NamedPlaybackRanges"));
        action->setStatusTip(tr("Keep and recall named playback bounds for this scene session."));
        carrier.insertAction(carrier.actions().value(1), action);
        connect(action, &QAction::triggered, this, [this, host, shelf, &carrier, ready, count, first, last] {
            auto* const popup = qobject_cast<QMenu*>(carrier.parentWidget());
            if (!popup || !host)
                return;
            // The native Options exec() still restores its old focus as it unwinds.
            // Start the modal only after that exact temporary popup is gone.
            connect(popup, &QObject::destroyed, this, [this, host, shelf, ready, count, first, last] {
                if (!host || QApplication::activePopupWidget() || QApplication::activeModalWidget())
                    return;
                if (QString const reason = ready(); !reason.isEmpty()) {
                    statusBar()->showMessage(reason, 6000);
                    if (host->isFloating())
                        QToolTip::showText(host->mapToGlobal(QPoint(12, 8)), reason, host);
                    return;
                }
                showPlaybackRanges(*host, *shelf, ready, [this, first, last](int start, int stop) {
                    if (start != first || stop != last)
                        setPlayRange(start - 1, stop - 1);
                }, count, first, last);
            }, Qt::QueuedConnection);
            popup->hide();
        });
    };
}
