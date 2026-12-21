// Eclipse - verify and compare two explicitly selected Storyboard picture range exports.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/io/StoryboardReferenceBundle.h"
#include "animation/ui/views/CameraFrameComparison.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"
#ifdef Q_OS_WIN
#include "platform/LocalFilesWindows.h"
#endif

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSlider>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cstring>

namespace {
QLabel* words(QWidget* owner, QString const& name, QString const& text = {})
{
    auto* const label = new QLabel(text, owner);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

void fit(QDialog& dialog, QSize preferred)
{
    QRect const room = dialog.parentWidget()->screen()->availableGeometry().adjusted(12, 12, -12, -18);
    dialog.resize(preferred.boundedTo(room.size()));
    dialog.move(room.center() - QPoint(dialog.width() / 2, dialog.height() / 2));
}

// Do not open a stock file chooser: it writes recent folders even on a cancelled comparison.
// The only dropped data accepted is one explicitly supplied local index path, not its contents.
class IndexField final : public QLineEdit {
public:
    IndexField(QString const& name, QWidget* parent) : QLineEdit(parent)
    {
        setObjectName(name);
        setMaxLength(256);
        setPlaceholderText(MainWindow::tr("Example: C:\\Review\\picture-range.json"));
    }

    QString path() const
    {
        auto path = text().trimmed();
        if (path.size() >= 2 && path.startsWith(u'"') && path.endsWith(u'"'))
            path = path.sliced(1, path.size() - 2);
        return path;
    }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override { allow(event); }
    void dragMoveEvent(QDragMoveEvent* event) override { allow(event); }
    void dropEvent(QDropEvent* event) override
    {
        auto const file = droppedPath(event);
        if (file.isEmpty()) {
            event->ignore();
        } else {
            setText(QDir::toNativeSeparators(file));
            event->setDropAction(Qt::CopyAction);
            event->accept();
        }
    }

private:
    static QString droppedPath(QDropEvent const* event)
    {
        if (!(event->possibleActions() & Qt::CopyAction))
            return {};
        auto const urls = event->mimeData()->urls();
        if (urls.size() != 1 || !urls.first().isLocalFile() || !urls.first().host().isEmpty())
            return {};
        auto const name = QDir::fromNativeSeparators(urls.first().toLocalFile());
        return name.size() <= 240 && name.endsWith(u"/picture-range.json") ? name : QString();
    }

    static void allow(QDropEvent* event)
    {
        if (!droppedPath(event).isEmpty()) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
        } else {
            event->ignore();
        }
    }
};

QImage wipePicture(std::array<QImage, 2> const& pair, int amount)
{
    if (!amount)
        return pair[1];
    if (amount == 100)
        return pair[0];

    // Join exact source columns before Qt scales the result. At fractional DPR, separately
    // drawing two scaled, clipped images can shift a sample even well away from the join.
    QImage result = pair[1].copy();
    if (result.isNull())
        return {};
    int const split = (result.width() * amount + 50) / 100;
    for (int row = 0; row < result.height(); ++row)
        std::memcpy(result.scanLine(row), pair[0].constScanLine(row), size_t(split) * sizeof(QRgb));
    return result;
}

QLineEdit* sourceLabel(QDialog& parent, QString const& name, QString const& path)
{
    auto* const text = new QLineEdit(QDir::toNativeSeparators(path), &parent);
    text->setObjectName(name);
    text->setReadOnly(true);
    text->setToolTip(text->text());
    text->setAccessibleDescription(text->text());
    text->setCursorPosition(0);
    return text;
}

#ifdef Q_OS_WIN
// Pin the already-open manifest's identity without reading its project bytes, media or sidecars.
// No save operation is performed here. Normal autosave resumes on every exit.
class ActiveProjectPin {
public:
    bool pin(QString const& file)
    {
        auto path = local_files_windows::absolute(file);
        if (!path || path->parts.size() < 2)
            return false;
        auto const leaf = path->parts.takeLast();
        if (!leaf.endsWith(QLatin1String(".ecl"), Qt::CaseInsensitive))
            return false;
        root = local_files_windows::directory(*path);
        if (!root)
            return false;
        held = local_files_windows::openAt(root->leaf(), leaf, false, FILE_READ_DATA);
        stamp = local_files_windows::inspect(held, false);
        return stamp && stamp->size && stamp->id.volume == root->identity().volume;
    }
    bool current() const { return stamp && local_files_windows::inspect(held, false) == stamp; }

private:
    std::optional<local_files_windows::Directory> root;
    local_files_windows::Handle held;
    std::optional<local_files_windows::Stamp> stamp;
};
#endif
} // namespace

void MainWindow::onActionCompareStoryboardRevisions()
{
    showStoryboardRevisionDialog();
}

int MainWindow::selectedStoryboardReference() const
{
    int const at = m_timeline->currentLayer();
    auto const& scene = m_document->scene();
    if (at < 0 || at >= scene.layers.size() || m_timeline->rowOfLayer(at) < 0
        || m_timeline->selectedLayers() != QVector<int>{at})
        return 0;
    auto const& layer = scene.layers[at];
    return layer.holdsDrawings() && layer.bitmap && layer.locked && layer.colourSpace == QLatin1String("sRGB")
        && !layer.drawings.isEmpty() && layer.drawings.size() == scene.frameCount() ? layer.id : 0;
}

void MainWindow::addStoryboardReferenceUpdate(ViewTitleBar& bar)
{
#ifdef Q_OS_WIN
    auto* const button = new QToolButton(&bar);
    auto const title = tr("Update Storyboard Reference Pictures");
    button->setObjectName(QStringLiteral("UpdateStoryboardReferencePictures"));
    button->setProperty("viewUtility", true);
    button->setText(tr("Ref…"));
    button->setToolTip(title);
    button->setAccessibleName(title);
    button->setAccessibleDescription(tr("Review two picture exports before updating the selected locked reference layer."));
    button->setAutoRaise(true);
    button->setFixedSize(36, 20);
    // Unlike a popup, this pointer route does not move focus out of a pending inline edit.
    // The command can refuse it without letting the edit be accepted by a focus-out.
    button->setFocusPolicy(Qt::TabFocus);
    button->hide();
    bar.setDockUtility(button);
    auto const refresh = [this, button, &bar] {
        bool const show = selectedStoryboardReference() > 0;
        if (show == button->isHidden()) {
            button->setVisible(show);
            bar.refresh();
        }
    };
    connect(m_document, &Document::changed, button, refresh);
    connect(m_timeline, &Timeline::currentCellChanged, button, refresh);
    connect(m_timeline, &Timeline::selectionChanged, button, refresh);
    connect(button, &QToolButton::clicked, this, [this, button] { showStoryboardRevisionDialog(button); });
    refresh();
#else
    Q_UNUSED(bar);
#endif
}

void MainWindow::showStoryboardRevisionDialog(QToolButton* updateButton)
{
    namespace Ref = storyboard_reference;
    if (m_storyboardRangeBusy || QApplication::activeModalWidget())
        return;
    bool const updating = updateButton != nullptr;
    QWidget* const host = updating ? updateButton->window() : this;
    auto const report = [this, updateButton](QString const& reason, int duration = 7500) {
        statusBar()->showMessage(reason, duration);
        if (updateButton && updateButton->window() != this)
            QToolTip::showText(updateButton->mapToGlobal(QPoint(0, updateButton->height())), reason, updateButton);
    };
    auto const unavailable = [this, updating] {
        if (updating && (m_playTimer.isActive() || m_shuttleTimer.isActive() || m_mini || (m_shuttle && m_shuttle->isSliderDown())))
            return tr("Pause playback or stop shuttling before updating reference pictures.");
        if (updating && (m_dbReadOnly || !m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol()))
            return tr("Open the standalone Animation scene before updating reference pictures.");
        if (updating && ((m_timeline && m_timeline->hasPendingEntry()) || (m_xsheet && m_xsheet->hasPendingEntry())))
            return tr("Finish or cancel the active Timeline or Xsheet entry before updating reference pictures.");
        if (m_playTimer.isActive())
            return tr("Pause playback before comparing Storyboard revisions.");
        if (hasSceneTextEditor())
            return updating ? tr("Finish or cancel the text in Camera or Drawing before updating reference pictures.")
                            : tr("Finish or cancel the text in Camera or Drawing before comparing Storyboard revisions.");
        if ((m_canvas && m_canvas->planeInputActive()) || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return updating ? tr("Finish or cancel the drawing gesture before updating reference pictures.")
                            : tr("Finish or cancel the drawing gesture before comparing Storyboard revisions.");
        return QString();
    };
    if (QString const reason = unavailable(); !reason.isEmpty()) {
        report(reason, 6000);
        return;
    }

    QScopedValueRollback<bool> const working(m_storyboardRangeBusy, true);
    QString const prior = m_path;
    Document::StoryboardReferenceTarget target;
#ifdef Q_OS_WIN
    ActiveProjectPin project;
    if (updating) {
        target = m_document->inspectStoryboardReference(selectedStoryboardReference());
        if (!target.issue.isEmpty()) {
            report(target.issue);
            return;
        }
        if (!project.pin(prior)) {
            report(tr("The already-open scene must be an ordinary local Windows NTFS project. No pictures were changed."));
            return;
        }
    }
#endif
    bool changed = false;
    QObject observation;
    auto const invalidate = [&changed] { changed = true; };
    connect(m_document, &Document::changed, &observation, invalidate);
    connect(m_document, &Document::resetDone, &observation, invalidate);
    connect(m_document, &Document::levelChanged, &observation, invalidate);
    connect(m_timeline, &Timeline::currentCellChanged, &observation, invalidate);
    if (updating)
        connect(m_timeline, &Timeline::selectionChanged, &observation, [&] {
            if (selectedStoryboardReference() != target.layerId)
                changed = true;
        });
    auto const current = [&] {
        if (changed || m_path != prior || !unavailable().isEmpty())
            return false;
#ifdef Q_OS_WIN
        return !updating || (selectedStoryboardReference() == target.layerId && project.current());
#else
        return !updating;
#endif
    };
    auto const title = updating ? tr("Update Storyboard Reference Pictures") : tr("Compare Storyboard Revisions");
    auto const stale = [&] {
        if (updating)
            report(tr("The scene, selection or active edit changed. No reference pictures were updated."));
    };

    QDialog input(host);
    input.setObjectName(updating ? QStringLiteral("StoryboardReferenceUpdateInputs") : QStringLiteral("StoryboardRevisionInputs"));
    input.setWindowTitle(title);
    input.setWindowModality(Qt::ApplicationModal);
    auto* const layout = new QVBoxLayout(&input);
    auto const addTarget = [&target, this](QDialog& dialog, QVBoxLayout& column) {
        auto* const name = new QLineEdit(target.layerName, &dialog);
        name->setObjectName(QStringLiteral("StoryboardReferenceUpdateLayer"));
        name->setReadOnly(true);
        name->setCursorPosition(0);
        auto const label = tr("Selected locked layer · ID %1").arg(target.layerId);
        name->setAccessibleName(label);
        name->setToolTip(target.layerName);
        auto* const row = new QFormLayout;
        row->addRow(label, name);
        column.addLayout(row);
    };
    if (updating)
        addTarget(input, *layout);
    layout->addWidget(words(&input, QStringLiteral("StoryboardRevisionInputHelp"),
        tr("Drop each exported picture-range.json into its box, or paste the full file path. Quoted paths from Copy as path also work.")));
    auto* const fields = new QFormLayout;
    auto* const left = new IndexField(QStringLiteral("StoryboardRevisionPathA"), &input);
    auto* const right = new IndexField(QStringLiteral("StoryboardRevisionPathB"), &input);
    fields->addRow(updating ? tr("Old revision &A:") : tr("Revision &A:"), left);
    fields->addRow(updating ? tr("New revision &B:") : tr("Revision &B:"), right);
    layout->addLayout(fields);
    layout->addWidget(words(&input, QStringLiteral("StoryboardRevisionInputScope"),
        updating ? tr("A must match every stored picture. B must use the same displayed frames, picture size, frame rate and panel timing. Neither WAV is read; scene audio stays as it is.")
                 : tr("Use the same displayed frames, picture size, frame rate and panel timing in both exports. Audio files are not read.")));
    auto* const error = words(&input, QStringLiteral("StoryboardRevisionInputIssue"));
    error->hide();
    layout->addWidget(error);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &input);
    auto* const compare = buttons->addButton(updating ? tr("Verify and Compare") : tr("Compare"), QDialogButtonBox::AcceptRole);
    compare->setObjectName(QStringLiteral("StoryboardRevisionCompare"));
    compare->setEnabled(false);
    layout->addWidget(buttons);
    auto const ready = [&] { compare->setEnabled(!left->path().isEmpty() && !right->path().isEmpty()); };
    connect(left, &QLineEdit::textChanged, &input, ready);
    connect(right, &QLineEdit::textChanged, &input, ready);
    connect(buttons, &QDialogButtonBox::accepted, &input, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &input, &QDialog::reject);
    connect(m_document, &Document::resetDone, &input, &QDialog::reject);

    Ref::Comparison revisions;
    std::array<QString, 2> paths;
    QVector<QImage> replacements;
    QString issue;
    auto const progress = [&](QString const& label, auto work) {
        QProgressDialog dialog(label, tr("Cancel"), 0, 2, host);
        dialog.setObjectName(QStringLiteral("StoryboardRevisionProgress"));
        dialog.setWindowTitle(title);
        dialog.setWindowModality(Qt::ApplicationModal);
        dialog.setMinimumDuration(0);
        dialog.setAutoClose(false);
        dialog.setAutoReset(false);
        dialog.show();
        return work([&](int done, int total, QString const& text) {
            if (dialog.wasCanceled() || !current())
                return false;
            dialog.setLabelText(text);
            if (dialog.maximum() != total + 1)
                dialog.setRange(0, total + 1);
            dialog.setValue(done);
            QApplication::processEvents();
            return !dialog.wasCanceled() && current();
        });
    };
    left->setFocus();
    for (;;) {
        fit(input, QSize(535, 240));
        if (input.exec() != QDialog::Accepted)
            return;
        if (!current()) {
            stale();
            return;
        }
        paths = {left->path(), right->path()};
        auto const result = progress(tr("Comparing the pictures..."), [&](Ref::Progress const& step) {
            return updating ? revisions.scanUpdate(paths, target.size, target.fps, target.images, replacements, step, issue)
                            : revisions.scan(paths, step, issue);
        });
        if (!current()) {
            stale();
            return;
        }
        if (result == Ref::Result::Cancelled)
            return;
        if (result == Ref::Result::Complete)
            break;
        error->setText(issue);
        error->show();
        left->setFocus(Qt::OtherFocusReason);
    }

    QDialog review(host);
    review.setObjectName(updating ? QStringLiteral("StoryboardReferenceUpdateReview") : QStringLiteral("StoryboardRevisionReview"));
    review.setWindowTitle(title);
    review.setWindowModality(Qt::ApplicationModal);
    auto* const view = new QVBoxLayout(&review);
    view->setContentsMargins(10, 8, 10, 8);
    view->setSpacing(5);
    if (updating)
        addTarget(review, *view);

    auto const& content = revisions.contents();
    auto const& changes = revisions.changedPixels();
    auto const changedCount = std::count_if(changes.cbegin(), changes.cend(), [](qint64 n) { return n != 0; });
    view->addWidget(words(&review, QStringLiteral("StoryboardRevisionSummary"),
        tr("Frames %1 to %2, %3 x %4 at %5 fps. %6 of %7 pictures changed.")
            .arg(content.frames.first().label).arg(content.frames.last().label).arg(content.size.width())
            .arg(content.size.height()).arg(QString::number(content.fps, 'g', 13)).arg(changedCount).arg(changes.size())));

    auto* const sources = new QHBoxLayout;
    auto* const a = sourceLabel(review, QStringLiteral("StoryboardRevisionSourceA"), paths[0]);
    auto* const b = sourceLabel(review, QStringLiteral("StoryboardRevisionSourceB"), paths[1]);
    a->setAccessibleName(tr("Exact Revision A index path"));
    b->setAccessibleName(tr("Exact Revision B index path"));
    sources->addWidget(words(&review, {}, tr("A:")));
    sources->addWidget(a, 1);
    sources->addWidget(words(&review, {}, tr("B:")));
    sources->addWidget(b, 1);
    view->addLayout(sources);
    view->addWidget(words(&review, QStringLiteral("StoryboardRevisionAlignment"),
        updating ? tr("Local frames 1 to %1 all match A. Aligned by displayed frame, not verified shot identity. Only changed pictures can be replaced; scene audio stays unchanged. Wipe: A left, B right.")
                       .arg(content.frames.size())
                 : tr("Aligned by displayed frame, not verified shot identity. Audio is not compared. Wipe: A left, B right.")));

    WindowFrameComparison display;
    auto* const image = new camera_frame_comparison::Preview(display, &review);
    image->setObjectName(QStringLiteral("StoryboardRevisionImage"));
    image->setAccessibleName(tr("Aligned wipe of Storyboard revisions"));
    image->setAccessibleDescription(tr("A is on the left and B is on the right. The checkerboard shows transparency."));
    image->setMinimumHeight(90);
    view->addWidget(image, 1);

    auto* const choices = new QHBoxLayout;
    auto* const frame = new QComboBox(&review);
    frame->setObjectName(QStringLiteral("StoryboardRevisionFrame"));
    frame->setAccessibleName(tr("Displayed Storyboard frame"));
    auto* const ranges = new QComboBox(&review);
    ranges->setObjectName(QStringLiteral("StoryboardRevisionChangedRanges"));
    ranges->setAccessibleName(tr("Jump to changed frame or range"));
    ranges->addItem(changedCount ? tr("Jump to changed range") : tr("No changed frames"));
    ranges->setEnabled(changedCount != 0);
    int firstChanged = -1;
    for (int i = 0; i < changes.size(); ++i)
        frame->addItem(tr("Frame %1").arg(content.frames[i].label));
    for (int i = 0; i < changes.size();) {
        if (!changes[i]) {
            ++i;
            continue;
        }
        int const first = i++;
        while (i < changes.size() && changes[i])
            ++i;
        qint64 const head = content.frames[first].label, tail = content.frames[i - 1].label;
        ranges->addItem(head == tail ? tr("Frame %1").arg(head) : tr("Frames %1 to %2").arg(head).arg(tail), first);
        if (firstChanged < 0)
            firstChanged = first;
    }
    choices->addWidget(frame, 1);
    choices->addWidget(ranges, 1);
    view->addLayout(choices);

    auto* const slider = new QHBoxLayout;
    auto* const wipe = new QSlider(Qt::Horizontal, &review);
    wipe->setObjectName(QStringLiteral("StoryboardRevisionWipe"));
    wipe->setAccessibleName(tr("Amount of Revision A shown"));
    wipe->setAccessibleDescription(tr("At zero only B is visible; at one hundred only A is visible."));
    wipe->setRange(0, 100);
    wipe->setValue(display.wipe);
    auto* const percent = words(&review, QStringLiteral("StoryboardRevisionWipePercent"), tr("50%"));
    percent->setMinimumWidth(percent->fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 3);
    slider->addWidget(words(&review, {}, tr("Only B")));
    slider->addWidget(wipe, 1);
    slider->addWidget(words(&review, {}, tr("Only A")));
    slider->addWidget(percent);
    view->addLayout(slider);

    auto* const detail = words(&review, QStringLiteral("StoryboardRevisionFrameDetail"));
    view->addWidget(detail);
    auto* const close = new QDialogButtonBox(QDialogButtonBox::Close, &review);
    if (updating) {
        auto* const confirm = new QCheckBox(tr("B is the revision I want for this layer"), &review);
        confirm->setObjectName(QStringLiteral("StoryboardReferenceUpdateConfirm"));
        view->addWidget(confirm, 0, Qt::AlignLeft);
        auto* const apply = close->addButton(tr("Update Pictures"), QDialogButtonBox::ApplyRole);
        apply->setObjectName(QStringLiteral("StoryboardReferenceUpdateApply"));
        apply->setAutoDefault(false);
        apply->setEnabled(false);
        connect(confirm, &QCheckBox::toggled, apply, &QPushButton::setEnabled);
        connect(apply, &QPushButton::clicked, &review, &QDialog::accept);
    }
    view->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, &review, &QDialog::reject);
    connect(m_document, &Document::changed, &review, &QDialog::reject);
    connect(m_document, &Document::resetDone, &review, &QDialog::reject);
    connect(m_document, &Document::levelChanged, &review, &QDialog::reject);
    connect(m_timeline, &Timeline::currentCellChanged, &review, &QDialog::reject);
    if (updating)
        connect(m_timeline, &Timeline::selectionChanged, &review, [&] {
            if (!current())
                review.reject();
        });

    std::array<QImage, 2> pictures;
    auto const updateWipe = [&] {
        display.frames[0].image = wipePicture(pictures, wipe->value());
        if (display.frames[0].image.isNull()) {
            issue = tr("Not enough memory to show the comparison.");
            review.reject();
            return false;
        }
        image->update();
        return true;
    };
    auto const showFrame = [&](int row) {
        auto pair = revisions.pictures(row, issue);
        if (pair[0].isNull() || !current()) {
            review.reject();
            return false;
        }
        pictures = std::move(pair);
        if (!updateWipe())
            return false;
        auto const& at = content.frames[row];
        detail->setText(tr("Scene %1, panel %2, panel frame %3%4. %5 pixels changed (colour or opacity).")
            .arg(at.scene).arg(at.panel).arg(at.panelFrame).arg(at.dissolve ? tr(" (blend)") : QString())
            .arg(changes[row]));
        return true;
    };
    frame->setCurrentIndex(std::max(0, firstChanged));
    bool const visible = showFrame(frame->currentIndex());
    if (visible) {
        connect(frame, &QComboBox::currentIndexChanged, &review, [&](int row) { showFrame(row); });
        connect(ranges, &QComboBox::activated, &review, [&](int choice) {
            if (choice > 0)
                frame->setCurrentIndex(ranges->itemData(choice).toInt());
        });
        connect(wipe, &QSlider::valueChanged, &review, [&](int amount) {
            percent->setText(tr("%1%").arg(amount));
            updateWipe();
        });
        fit(review, QSize(665, 518));
        frame->setFocus();
        if (review.exec() == QDialog::Accepted && updating) {
            if (!current()) {
                stale();
                return;
            }
            auto const result = progress(tr("Rechecking both picture ranges..."), [&](Ref::Progress const& step) {
                return revisions.validateUpdateSources(step, issue);
            });
            if (!current()) {
                stale();
                return;
            }
            if (result == Ref::Result::Complete) {
                issue = m_document->replaceStoryboardReferencePictures(target, replacements);
                if (issue.isEmpty())
                    report(tr("Updated %1 reference pictures in the selected layer. Scene audio is unchanged.").arg(changedCount));
                else
                    report(issue);
                return;
            }
        }
    }
    if (!issue.isEmpty() && current())
        report(issue);
    else if (!current())
        stale();
}
