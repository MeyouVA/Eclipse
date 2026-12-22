// Eclipse - assemble an independent picture-only storyboard from exactly checked panels.
#include "board/ui/BoardWindow.h"

#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"

#include <QApplication>
#include <QDialog>
#include <QStatusBar>
#include <QTimer>
#include <QToolTip>

#ifdef Q_OS_WIN
#include "board/model/BoardProjectFolder.h"
#include "board/ui/export/BoardClosedPictureArt.h"
#include "board/ui/export/BoardLocalPictureSourceWindows.h"
#include "platform/LocalFolderStagingWindows.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSignalBlocker>
#include <QUndoStack>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace {
namespace Local = local_files_windows;
using board_review_art::Source;
constexpr int maxSourcePanels = 2048;
constexpr int maxPanels = 32;
constexpr int maxFrames = 24000;
constexpr qint64 artworkBudget = 48 * 1024 * 1024;
QString const prefix = QStringLiteral(".eclipse-alternate-");

QString tr(char const* text) { return QCoreApplication::translate("BoardAlternateCut", text); }

QString ordinal(int shot, int panel) { return tr("S%1 P%2").arg(shot + 1).arg(panel + 1); }

QString frames(int offset, int first, int length)
{
    return tr("%1–%2").arg(BoardFrameNumbers::display(offset, first))
        .arg(BoardFrameNumbers::display(offset, first + length - 1));
}

QLabel* plain(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

struct Placement {
    int row;
    int shot;
    int panel;
    int start;
    int dissolve;
};

struct Cut {
    QVector<Placement> rows;
    int length = 0;
    QString problem;
};

Cut layoutCut(BoardProject const& board, QVector<BoardSpan> const& spans, QVector<int> const& order)
{
    Cut cut;
    if (order.isEmpty()) {
        cut.problem = tr("Check the whole panels you want to copy.");
        return cut;
    }
    int last = -1, shot = -1, panel = -1;
    for (int row : order) {
        auto const& span = spans[row];
        if (last < 0 || spans[last].shot != span.shot) {
            ++shot;
            panel = 0;
        } else {
            ++panel;
        }
        int dissolve = 0;
        if (span.shot > 0 && span.panel == 0) {
            dissolve = board.shots[span.shot].dissolve;
            if (dissolve > 0 && (last != row - 1 || panel != 0) && cut.problem.isEmpty()) {
                auto const& required = spans[row - 1];
                cut.problem = tr("%1 dissolves from %2. Put that exact panel directly before it.")
                    .arg(ordinal(span.shot, span.panel), ordinal(required.shot, required.panel));
            }
        }
        cut.rows.append({row, shot, panel, cut.length, dissolve});
        cut.length += span.length;
        last = row;
    }
    if (cut.length > maxFrames)
        cut.problem = tr("Keep this cut within %1 frames.").arg(maxFrames);
    return cut;
}

BoardProject copyCut(BoardProject const& board, QVector<BoardSpan> const& spans, Cut const& cut, QString const& name)
{
    BoardProject copy;
    copy.name = name;
    copy.width = board.width;
    copy.height = board.height;
    copy.fps = board.fps;
    // This is a new timing arrangement. Frame 1 is independent of the source display offset.
    copy.captionFields.clear();
    QSet<QString> used;
    for (auto const& position : cut.rows) {
        auto const& original = spans[position.row];
        auto const& scene = board.shots[original.shot];
        if (position.panel == 0)
            copy.shots.append({scene.name, scene.sequence, scene.act, {}, position.dissolve, scene.namesLocked});
        auto panel = scene.panels[original.panel];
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
            used.insert(caption.field.trimmed().toCaseFolded());
        copy.shots.last().panels.append(std::move(panel));
    }
    auto const defaults = Storyboard::defaultCaptionFields();
    for (auto const& field : board.captionFields)
        if (defaults.contains(field, Qt::CaseInsensitive) || used.contains(field.trimmed().toCaseFolded()))
            copy.captionFields.append(field);
    return copy;
}

QString artworkProblem(BoardProject const& board, QVector<BoardSpan> const& spans, Cut const& cut)
{
    qint64 remaining = artworkBudget;
    for (auto const& p : cut.rows) {
        auto const& span = spans[p.row];
        auto const& scene = board.shots[span.shot];
        auto const& panel = scene.panels[span.panel];
        qint64 const weight = BoardDocument::panelPickupWeight(panel);
        if (std::max({scene.name.size(), scene.sequence.size(), scene.act.size()}) > 4096)
            return tr("%1 has oversized scene labels.").arg(ordinal(span.shot, span.panel));
        if (weight < 0 || weight > remaining)
            return tr("%1 exceeds the artwork limit. Check fewer panels.").arg(ordinal(span.shot, span.panel));
        remaining -= weight;
        if (!board_closed_picture::supported(panel))
            return tr("%1 has linked or unsupported artwork. Choose self-contained editable art.").arg(ordinal(span.shot, span.panel));
        int last = -1;
        for (auto const& key : panel.camera) {
            if (key.frame <= last || key.frame >= span.length || !BoardCamera::valid(key.pose))
                return tr("%1 has unsupported camera keys.").arg(ordinal(span.shot, span.panel));
            last = key.frame;
        }
    }
    return {};
}

struct Destination {
    Local::Path parent;
    Local::Directory held;
    QString folder;
    QString file;
};

class AlternateCutDialog final : public QDialog {
    static QString tr(char const* text) { return QCoreApplication::translate("BoardAlternateCut", text); }

public:
    AlternateCutDialog(QWidget& host, BoardDocument const& document, Source source, QVector<BoardSpan> spans,
                       std::function<QString()> block)
        : QDialog(&host), m_document(document), m_source(std::move(source)), m_spans(std::move(spans)),
          m_block(std::move(block))
    {
        setObjectName(QStringLiteral("BoardAlternateCutDialog"));
        setWindowTitle(tr("Assemble Alternate Cut"));
        setWindowModality(Qt::ApplicationModal);
        setAttribute(Qt::WA_DeleteOnClose);
        auto* const outer = new QVBoxLayout(this);
        outer->addWidget(plain(tr("Check panels to add them in that order. The new cut starts at frame 1. "
                                  "It keeps editable art, captions, holds and camera keys. "
                                  "No soundtrack is read or copied. Library and private review data stay in the original."), this));
        auto* const grid = new QGridLayout;
        grid->addWidget(plain(tr("Source panels"), this), 0, 0);
        grid->addWidget(plain(tr("New order · original → new"), this), 0, 1);
        m_sources = makeList(grid, 0, "BoardAlternateCutSources", tr("Source storyboard panels"),
            tr("Space checks a whole panel. Highlighting a row does not include it."));
        m_mapping = makeList(grid, 1, "BoardAlternateCutOrder", tr("Original and new panel and frame ranges"),
            tr("Frame ranges are inclusive. Select a row and use Move Up or Move Down to change order."));
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 1);
        grid->setRowStretch(1, 1);
        auto* const moves = new QHBoxLayout;
        m_up = makeButton(tr("Move Up"), "BoardAlternateCutUp");
        m_down = makeButton(tr("Move Down"), "BoardAlternateCutDown");
        moves->addWidget(m_up);
        moves->addWidget(m_down);
        moves->addStretch();
        grid->addLayout(moves, 2, 1);
        outer->addLayout(grid, 1);

        auto const& project = m_document.project();
        for (auto const& span : m_spans) {
            auto const& scene = project.shots[span.shot];
            auto const& panel = scene.panels[span.panel];
            QString const identity = ordinal(span.shot, span.panel);
            QString const names = tr("%1 / %2").arg(scene.name.left(160), panel.name.left(160));
            auto* const item = new QListWidgetItem(tr("%1  |  %2").arg(identity, names.simplified()), m_sources);
            QString const detail = tr("%1, original frames %2 inclusive\n%3")
                .arg(identity, frames(project.startFrame, span.start, span.length), names);
            describe(*item, detail);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Unchecked);
        }
        auto* const pathLabel = plain(tr("&New cut folder (full local path)"), this);
        m_path = new QLineEdit(this);
        m_path->setObjectName(QStringLiteral("BoardAlternateCutFolder"));
        m_path->setAccessibleName(tr("Full path to the new cut folder"));
        m_path->setToolTip(tr("Enter a new folder inside an existing local folder. The .ecb uses the same name as the new folder."));
        QDir parent = QFileInfo(m_source.path).absoluteDir();
        if (parent.cdUp())
            m_path->setText(QDir::toNativeSeparators(parent.filePath(QStringLiteral("Alternate Cut"))));
        pathLabel->setBuddy(m_path);
        outer->addWidget(pathLabel);
        m_checkFolder = makeButton(tr("Check Folder"), "BoardAlternateCutCheckFolder");
        auto* const pathRow = new QHBoxLayout;
        pathRow->addWidget(m_path, 1);
        pathRow->addWidget(m_checkFolder);
        outer->addLayout(pathRow);

        m_status = plain({}, this);
        m_status->setObjectName(QStringLiteral("BoardAlternateCutStatus"));
        outer->addWidget(m_status);
        auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
        m_create = buttons->addButton(tr("Create Picture-Only Cut"), QDialogButtonBox::ActionRole);
        m_create->setObjectName(QStringLiteral("BoardAlternateCutCreate"));
        m_create->setAutoDefault(false);
        buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
        outer->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(m_sources, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
            if (m_stale)
                return;
            int const row = m_sources->row(item);
            if (item->checkState() == Qt::Checked) {
                if (m_order.contains(row))
                    return;
                if (m_order.size() >= maxPanels) {
                    QSignalBlocker const quiet(m_sources);
                    item->setCheckState(Qt::Unchecked);
                    forgetFolder();
                    m_status->setText(tr("Check at most %1 panels. This panel was not included.").arg(maxPanels));
                    return;
                }
                m_order.append(row);
            } else {
                m_order.removeOne(row);
            }
            updateCut();
        });
        connect(m_mapping, &QListWidget::currentRowChanged, this, [this] { updateMoves(); });
        connect(m_up, &QPushButton::clicked, this, [this] { movePanel(-1); });
        connect(m_down, &QPushButton::clicked, this, [this] { movePanel(1); });
        connect(m_path, &QLineEdit::textChanged, this, [this] { forgetFolder(); updateStatus(); });
        connect(m_checkFolder, &QPushButton::clicked, this, [this] { checkFolder(); });
        connect(m_create, &QPushButton::clicked, this, [this] { create(); });
        updateCut();
        QRect const work = host.screen()->availableGeometry().adjusted(12, 12, -12, -16);
        resize(QSize(610, 448).boundedTo(work.size()));
        move(work.center() - QPoint(width() / 2, height() / 2));
        m_sources->setCurrentRow(0);
        m_sources->setFocus();
    }

    QString const& publishedFile() const { return m_published; }
    bool closedWhileActive() const { return m_activeClose; }

    void done(int result) override
    {
        m_activeClose = isActiveWindow();
        QDialog::done(result);
    }

    void invalidate()
    {
        m_stale = true;
        forgetFolder();
        m_checkFolder->setEnabled(false);
        m_sources->setEnabled(false);
        m_mapping->setEnabled(false);
        m_path->setEnabled(false);
        updateMoves();
        updateStatus();
    }

private:
    static void describe(QListWidgetItem& item, QString const& text)
    {
        item.setData(Qt::AccessibleTextRole, text);
        item.setToolTip(QStringLiteral("<qt>%1</qt>").arg(text.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"))));
    }

    QListWidget* makeList(QGridLayout* grid, int column, char const* name, QString const& title, QString const& help)
    {
        auto* const list = new QListWidget(this);
        list->setObjectName(QLatin1String(name));
        list->setAccessibleName(title);
        list->setAccessibleDescription(help);
        list->setEditTriggers(QAbstractItemView::NoEditTriggers);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setTextElideMode(Qt::ElideRight);
        list->setMinimumSize(0, 75);
        grid->addWidget(list, 1, column);
        return list;
    }

    QPushButton* makeButton(QString const& text, char const* name)
    {
        auto* const button = new QPushButton(text, this);
        button->setObjectName(QLatin1String(name));
        button->setAutoDefault(false);
        return button;
    }

    void forgetFolder()
    {
        m_reviewed.reset();
        m_create->setEnabled(false);
    }

    void updateCut(int preferred = -1)
    {
        if (m_stale || !m_block().isEmpty()) {
            invalidate();
            return;
        }
        forgetFolder();
        int const previous = preferred < 0 ? m_mapping->currentRow() : preferred;
        auto const& board = m_document.project();
        m_cut = layoutCut(board, m_spans, m_order);
        m_mapping->clear();
        for (auto const& p : m_cut.rows) {
            auto const& old = m_spans[p.row];
            QString const title = tr("%1 → %2\n%3 → %4  (%5)")
                .arg(ordinal(old.shot, old.panel), ordinal(p.shot, p.panel),
                    frames(board.startFrame, old.start, old.length), frames(0, p.start, old.length))
                .arg(old.length);
            auto* const item = new QListWidgetItem(title, m_mapping);
            describe(*item, p.dissolve > 0 ? tr("%1\nIncoming dissolve: %2 frames.").arg(title).arg(std::min(old.length, p.dissolve)) : title);
        }
        if (previous >= 0 && m_mapping->count() > 0)
            m_mapping->setCurrentRow(std::min(previous, m_mapping->count() - 1));
        updateMoves();
        updateStatus();
    }

    void updateMoves()
    {
        int const row = m_mapping->currentRow();
        m_up->setEnabled(!m_stale && row > 0);
        m_down->setEnabled(!m_stale && row >= 0 && row + 1 < m_mapping->count());
    }

    void movePanel(int step)
    {
        int const row = m_mapping->currentRow(), next = row + step;
        if (m_stale || row < 0 || next < 0 || next >= m_order.size())
            return;
        m_order.swapItemsAt(row, next);
        updateCut(next);
        if (auto* const item = m_mapping->currentItem())
            m_mapping->scrollToItem(item);
    }

    void updateStatus()
    {
        if (m_stale) {
            m_status->setText(tr("The storyboard changed. Close and reopen Alternate Cut."));
            return;
        }
        m_checkFolder->setEnabled(m_cut.problem.isEmpty() && !m_path->text().isEmpty());
        if (!m_cut.problem.isEmpty())
            m_status->setText(m_cut.problem);
        else
            m_status->setText(tr("%1 panels · frames 1–%2. Check the new folder before creating.").arg(m_order.size()).arg(m_cut.length));
    }

    bool current()
    {
        if (!m_stale && m_block().isEmpty())
            return true;
        invalidate();
        return false;
    }

    void checkFolder()
    {
        forgetFolder();
        if (!current() || !m_cut.problem.isEmpty())
            return;
        QString const art = artworkProblem(m_document.project(), m_spans, m_cut);
        if (!art.isEmpty()) {
            m_status->setText(art);
            return;
        }
        auto const input = board_local_picture::pinSource(m_source.path);
        if (!input || input->stamp != m_source) {
            invalidate();
            m_status->setText(tr("The source file changed or is unavailable. Reopen the storyboard before making a copy."));
            return;
        }
        auto path = Local::absolute(m_path->text());
        if (!path || path->parts.size() < 2) {
            m_status->setText(tr("Enter the full path to a new folder inside an existing local folder."));
            return;
        }
        QString const folder = path->parts.takeLast();
        QString const leaf = folder + QStringLiteral(".ecb");
        constexpr qsizetype longestAsset = sizeof("/elements/drawings/") - 1 + 64 + sizeof(".ecd") - 1;
        if (!BoardProject::validName(folder) || !Local::ordinaryName(leaf) || folder.endsWith(u".ecb", Qt::CaseInsensitive)
            || folder.endsWith(u".ecbz", Qt::CaseInsensitive) || path->text().size() + 1
                + std::max({folder.size() + longestAsset, folder.size() + 1 + leaf.size(), prefix.size() + 32 + longestAsset}) > Local::maxPath) {
            m_status->setText(tr("Choose a shorter ordinary folder name and path, not an .ecb filename."));
            return;
        }
        auto output = Local::directory(*path, FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY);
        if (!output) {
            m_status->setText(tr("Choose a writable local Windows NTFS parent folder without links."));
            return;
        }
        if (std::find(output->ids.cbegin(), output->ids.cend(), input->parent.identity()) != output->ids.cend()) {
            m_status->setText(tr("Choose a folder outside the source storyboard folder."));
            return;
        }
        if (!Local::absent(output->leaf(), folder)) {
            m_status->setText(tr("That folder exists or is unavailable. Nothing will be replaced."));
            return;
        }
        QString const file = QDir(path->text()).filePath(folder + u'/' + leaf);
        m_reviewed.emplace(Destination{std::move(*path), std::move(*output), folder, file});
        m_create->setEnabled(true);
        m_status->setText(tr("Folder checked. Frames 1–%1 at %2 fps. The .ecb will use the folder name.")
            .arg(m_cut.length).arg(m_document.project().fps, 0, 'g', 10));
    }

    void create()
    {
        if (!m_reviewed || !current())
            return;
        Destination target = std::move(*m_reviewed);
        forgetFolder();
        QString problem;
        auto const write = [&] {
            auto const fail = [&](char const* message) {
                problem = tr(message);
                return false;
            };
            auto const input = board_local_picture::pinSource(m_source.path);
            if (!input || input->stamp != m_source)
                return fail("The source file changed or is unavailable. No alternate cut was published.");
            auto const parent = Local::directory(target.parent);
            if (!parent || parent->ids != target.held.ids
                || std::find(parent->ids.cbegin(), parent->ids.cend(), input->parent.identity()) != parent->ids.cend())
                return fail("The checked parent folder moved or changed. No alternate cut was published.");
            if (!Local::absent(target.held.leaf(), target.folder))
                return fail("That folder now exists or is unavailable. Nothing was replaced.");
            problem = artworkProblem(m_document.project(), m_spans, m_cut);
            if (!problem.isEmpty())
                return false;
            auto const copy = copyCut(m_document.project(), m_spans, m_cut, target.folder);
            Local::StagedFolder stage(target.held.leaf(), prefix);
            if (!stage.isValid())
                return fail("Could not prepare a temporary sibling folder. No alternate cut was published.");
            if (!BoardProjectFolder::writeEditableCut(copy,
                    [&](QString const& path, QByteArray const& bytes) { return stage.addFolderFile(path, bytes); }, &problem))
                return false;
            auto const latest = Local::inspect(input->handle, false);
            if (!m_block().isEmpty() || !latest || board_local_picture::sourceStamp(m_source.path, *latest) != m_source)
                return fail("The storyboard changed. No alternate cut was published.");
            auto const finalParent = Local::directory(target.parent);
            if (!finalParent || finalParent->ids != target.held.ids || !stage.publish(target.held.leaf(), target.folder))
                return fail("The new folder could not be published. Existing files were not replaced.");
            return true;
        };
        if (!write()) {
            m_status->setText(problem);
            return;
        }
        m_published = std::move(target.file);
        accept();
    }

    BoardDocument const& m_document;
    Source const m_source;
    QVector<BoardSpan> const m_spans;
    std::function<QString()> const m_block;
    QVector<int> m_order;
    Cut m_cut;
    std::optional<Destination> m_reviewed;
    QString m_published;
    QListWidget* m_sources = nullptr;
    QListWidget* m_mapping = nullptr;
    QLineEdit* m_path = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_up = nullptr;
    QPushButton* m_down = nullptr;
    QPushButton* m_checkFolder = nullptr;
    QPushButton* m_create = nullptr;
    bool m_stale = false;
    bool m_activeClose = false;
};
} // namespace
#endif

void BoardWindow::showAlternateCut(QWidget& source, QWidget* previousFocus)
{
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget() || m_exporting || source.visibleRegion().isEmpty())
        return;
    auto const message = [&](QString const& text) {
        statusBar()->showMessage(text, 6500);
        if (source.window() != this)
            QToolTip::showText(source.mapToGlobal(QPoint(0, source.height())), text, &source);
    };
#ifdef Q_OS_WIN
    QPointer<QWidget> const origin(&source);
    auto const selected = m_selected;
    int const frame = m_timeline->frame();
    QString const path = m_document.path();
    auto const block = [this, origin, selected, frame, path]() -> QString {
        if (!origin || origin->visibleRegion().isEmpty() || path.isEmpty() || path != m_document.path()
            || !m_document.packPath().isEmpty() || m_document.isLegacyProject() || selected != m_selected
            || frame != m_timeline->frame())
            return tr("Alternate Cut requires the same open plain storyboard and panel.");
        if (m_playback->playing())
            return tr("Pause playback before assembling an alternate cut.");
        if (m_stage->canvas()->textEntryActive())
            return tr("Use Go to Stage to finish or cancel text before assembling an alternate cut.");
        if (m_captions->hasUncommittedPanelEdit() || m_captions->panelFieldHasFocus())
            return tr("Finish or cancel the pending Inspector edit before assembling an alternate cut.");
        auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
        if ((caption && m_captions->isAncestorOf(caption)) || m_stage->canvas()->planeInputActive())
            return tr("Finish the active caption or drawing edit before assembling an alternate cut.");
        return {};
    };
    if (QString const issue = block(); !issue.isEmpty()) {
        message(issue);
        return;
    }
    auto const pinned = board_review_art::localSource(path);
    if (!pinned) {
        message(tr("Alternate Cut requires an ordinary plain storyboard in a local Windows NTFS folder."));
        return;
    }
    auto spans = m_document.project().spans();
    if (spans.isEmpty() || spans.size() > maxSourcePanels) {
        message(tr("Alternate Cut supports a source storyboard of up to %1 panels.").arg(maxSourcePanels));
        return;
    }

    auto* const dialog = new AlternateCutDialog(*source.window(), m_document, *pinned, std::move(spans), block);
    connect(&m_document, &BoardDocument::projectAboutToReset, dialog, &AlternateCutDialog::invalidate);
    connect(&m_document, &BoardDocument::projectChanged, dialog, &AlternateCutDialog::invalidate);
    connect(m_document.undoStack(), &QUndoStack::indexChanged, dialog, &AlternateCutDialog::invalidate);
    connect(m_document.undoStack(), &QUndoStack::cleanChanged, dialog, &AlternateCutDialog::invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, dialog, [dialog, frame](int at) {
        if (at != frame)
            dialog->invalidate();
    });
    connect(m_playback, &BoardPlayback::playingChanged, dialog, [dialog](bool playing) {
        if (playing)
            dialog->invalidate();
    });
    connect(&source, &QObject::destroyed, dialog, &AlternateCutDialog::invalidate);
    m_exporting = true;
    m_preparingEditableCut = true;
    auto const restore = std::make_shared<bool>(false);
    QPointer<QWidget> const ownerWindow(source.window());
    QPointer<QWidget> const focus(previousFocus && previousFocus->window() == ownerWindow ? previousFocus : &source);
    connect(dialog, &QDialog::finished, this, [this, dialog, restore](int result) {
        *restore = dialog->closedWhileActive();
        if (result == QDialog::Accepted && !dialog->publishedFile().isEmpty())
            statusBar()->showMessage(tr("Alternate cut created at %1. The open storyboard was not saved.")
                .arg(QDir::toNativeSeparators(dialog->publishedFile())), 6500);
    });
    connect(dialog, &QObject::destroyed, this, [this, origin, ownerWindow, focus, restore] {
        m_exporting = false;
        m_preparingEditableCut = false;
        if (!*restore || !origin || !ownerWindow || !focus)
            return;
        QTimer::singleShot(0, focus, [origin, ownerWindow, focus] {
            // Restore only the original visible control, never a different active window.
            if (!origin || !ownerWindow || !focus || origin->window() != ownerWindow || focus->window() != ownerWindow
                || !focus->isEnabled() || focus->visibleRegion().isEmpty() || QApplication::activeModalWidget()
                || QApplication::applicationState() != Qt::ApplicationActive)
                return;
            auto* const active = QApplication::activeWindow();
            if (active && active != ownerWindow)
                return;
            if (!active)
                ownerWindow->activateWindow();
            focus->setFocus(Qt::OtherFocusReason);
        });
    });
    dialog->show();
#else
    Q_UNUSED(previousFocus);
    message(tr("Alternate Cut currently requires a plain local Windows NTFS storyboard."));
#endif
}
