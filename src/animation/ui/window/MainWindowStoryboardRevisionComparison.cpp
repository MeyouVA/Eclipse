// Eclipse - read-only A/B of two explicitly selected Storyboard picture range exports.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/io/StoryboardReferenceBundle.h"
#include "animation/ui/views/CameraFrameComparison.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QApplication>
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
} // namespace

void MainWindow::onActionCompareStoryboardRevisions()
{
    namespace Ref = storyboard_reference;
    if (m_storyboardRangeBusy || QApplication::activeModalWidget())
        return;
    auto const unavailable = [this] {
        if (m_playTimer.isActive())
            return tr("Pause playback before comparing Storyboard revisions.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing before comparing Storyboard revisions.");
        if ((m_canvas && m_canvas->planeInputActive()) || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before comparing Storyboard revisions.");
        return QString();
    };
    if (QString const reason = unavailable(); !reason.isEmpty()) {
        statusBar()->showMessage(reason, 6000);
        return;
    }

    QScopedValueRollback<bool> const working(m_storyboardRangeBusy, true);
    QString const prior = m_path;
    bool changed = false;
    QObject observation;
    auto const invalidate = [&changed] { changed = true; };
    connect(m_document, &Document::changed, &observation, invalidate);
    connect(m_document, &Document::resetDone, &observation, invalidate);
    connect(m_document, &Document::levelChanged, &observation, invalidate);
    connect(m_timeline, &Timeline::currentCellChanged, &observation, invalidate);
    auto const current = [&] { return !changed && m_path == prior && unavailable().isEmpty(); };
    auto const title = tr("Compare Storyboard Revisions");

    QDialog input(this);
    input.setObjectName(QStringLiteral("StoryboardRevisionInputs"));
    input.setWindowTitle(title);
    input.setWindowModality(Qt::ApplicationModal);
    auto* const layout = new QVBoxLayout(&input);
    layout->addWidget(words(&input, QStringLiteral("StoryboardRevisionInputHelp"),
        tr("Drop each exported picture-range.json into its box, or paste the full file path. Quoted paths from Copy as path also work.")));
    auto* const fields = new QFormLayout;
    auto* const left = new IndexField(QStringLiteral("StoryboardRevisionPathA"), &input);
    auto* const right = new IndexField(QStringLiteral("StoryboardRevisionPathB"), &input);
    fields->addRow(tr("Revision &A:"), left);
    fields->addRow(tr("Revision &B:"), right);
    layout->addLayout(fields);
    layout->addWidget(words(&input, QStringLiteral("StoryboardRevisionInputScope"),
        tr("Use the same displayed frames, picture size, frame rate and panel timing in both exports. Audio files are not read.")));
    auto* const error = words(&input, QStringLiteral("StoryboardRevisionInputIssue"));
    error->hide();
    layout->addWidget(error);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &input);
    auto* const compare = buttons->addButton(tr("Compare"), QDialogButtonBox::AcceptRole);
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
    QString issue;
    left->setFocus();
    for (;;) {
        fit(input, QSize(535, 240));
        if (input.exec() != QDialog::Accepted || !current())
            return;
        paths = {left->path(), right->path()};
        Ref::Result result;
        {
            QProgressDialog progress(tr("Comparing the pictures..."), tr("Cancel"), 0, 2, this);
            progress.setObjectName(QStringLiteral("StoryboardRevisionProgress"));
            progress.setWindowTitle(title);
            progress.setWindowModality(Qt::ApplicationModal);
            progress.setMinimumDuration(0);
            progress.setAutoClose(false);
            progress.setAutoReset(false);
            progress.show();
            result = revisions.scan(paths, [&](int done, int total, QString const& label) {
                if (progress.wasCanceled() || !current())
                    return false;
                progress.setLabelText(label);
                if (progress.maximum() != total + 1)
                    progress.setRange(0, total + 1);
                progress.setValue(done);
                QApplication::processEvents();
                return !progress.wasCanceled() && current();
            }, issue);
        }
        if (!current() || result == Ref::Result::Cancelled)
            return;
        if (result == Ref::Result::Complete)
            break;
        error->setText(issue);
        error->show();
        left->setFocus(Qt::OtherFocusReason);
    }

    QDialog review(this);
    review.setObjectName(QStringLiteral("StoryboardRevisionReview"));
    review.setWindowTitle(title);
    review.setWindowModality(Qt::ApplicationModal);
    auto* const view = new QVBoxLayout(&review);
    view->setContentsMargins(10, 8, 10, 8);
    view->setSpacing(5);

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
        tr("Aligned by displayed frame, not verified shot identity. Audio is not compared. Wipe: A left, B right.")));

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
    view->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, &review, &QDialog::reject);
    connect(m_document, &Document::changed, &review, &QDialog::reject);
    connect(m_document, &Document::resetDone, &review, &QDialog::reject);
    connect(m_document, &Document::levelChanged, &review, &QDialog::reject);
    connect(m_timeline, &Timeline::currentCellChanged, &review, &QDialog::reject);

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
        review.exec();
    }
    if (!issue.isEmpty() && current())
        statusBar()->showMessage(issue, 7500);
}
