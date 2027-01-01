// Eclipse - a bounded Camera contact sheet for deliberate, read-only frame review.
#include "animation/ui/window/MainWindow.h"

#include "actions/manager/ActionManager.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/views/CameraFrameComparison.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QDialog>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSlider>
#include <QStatusBar>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <utility>

#ifdef Q_OS_WIN
#include "platform/LocalFilesWindows.h"
#endif

namespace {
constexpr int maximumFrames = 12;
constexpr qint64 maximumRenderPixels = 32 * 1024 * 1024;
constexpr int gutter = 8;
constexpr int captionHeight = 27;

QString words(char const* text) { return QCoreApplication::translate("CameraContactSheet", text); }

QLabel* plain(QWidget* parent, QString const& text, char const* name = nullptr)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    if (name)
        label->setObjectName(QLatin1String(name));
    return label;
}

QVector<int> framesFor(QString const& text, int available)
{
    static QRegularExpression const digits(QStringLiteral("\\A[0-9]{1,10}\\z"));
    if (text.size() > 160)
        return {};
    auto const parts = text.split(u',');
    if (parts.size() < 2 || parts.size() > maximumFrames)
        return {};
    QVector<int> frames;
    for (QString const& part : parts) {
        QString const trimmed = part.trimmed();
        if (!digits.match(trimmed).hasMatch())
            return {};
        bool valid = false;
        int const displayed = trimmed.toInt(&valid);
        if (!valid || displayed < 1 || displayed > available || frames.contains(displayed - 1))
            return {};
        frames.append(displayed - 1);
    }
    return frames;
}

QString frameLabel(int frame) { return words("Frame %1").arg(frame + 1); }

QImage makeSheet(Scene const& scene, QVector<int> const& frames, QFont font, QString& issue)
{
    QSize const output(scene.width, scene.height);
    if (scene.layers.size() > 64) {
        issue = words("This contact sheet supports up to 64 ordinary scene layers.");
        return {};
    }
    for (int at = 0; at < scene.layers.size(); ++at) {
        if (!scene.layers[at].links.isEmpty()) {
            issue = words("Driven layer links are not supported by this contact sheet.");
            return {};
        }
        int parent = at;
        qsizetype remaining = scene.layers.size();
        while (parent >= 0 && remaining-- > 0)
            parent = scene.parentIndex(parent);
        if (parent >= 0) {
            issue = words("The contact sheet cannot follow a circular layer hierarchy.");
            return {};
        }
    }
    if (QString const why = camera_frame_comparison::captureProblem(scene, frames.first()); !why.isEmpty()) {
        issue = words("No contact sheet was made. %1").arg(why);
        return {};
    }
    qint64 const pixels = qint64(output.width()) * output.height();
    if (pixels * frames.size() > maximumRenderPixels) {
        issue = words("This selection exceeds the contact sheet render limit. Choose fewer frames at this scene resolution.");
        return {};
    }
    // Render the exact Camera output first, then make equal-sized review thumbnails.
    QSize const tile = (output.width() <= 320 && output.height() <= 200 ? output
        : output.scaled(QSize(320, 200), Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
    font.setPixelSize(18);
    QFontMetrics const labels(font);
    int cellWidth = tile.width();
    for (int frame : frames)
        cellWidth = std::max(cellWidth, labels.horizontalAdvance(frameLabel(frame)) + 2 * gutter);
    int const columns = std::min(3, int(frames.size()));
    int const rows = (int(frames.size()) + columns - 1) / columns;
    int const cellHeight = tile.height() + captionHeight;
    QImage sheet(columns * cellWidth + (columns + 1) * gutter,
                 rows * cellHeight + (rows + 1) * gutter, QImage::Format_ARGB32_Premultiplied);
    if (sheet.isNull()) {
        issue = words("There is not enough memory to make this contact sheet.");
        return {};
    }
    sheet.fill(QColor(42, 46, 55));
    QPainter painter(&sheet);
    painter.setFont(font);
    painter.setPen(QColor(246, 247, 249));
    for (qsizetype n = 0; n < frames.size(); ++n) {
        int const frame = frames[n];
        QString problem;
        QImage image = camera_frame_comparison::captureFrame(scene, frame, problem);
        if (image.isNull()) {
            issue = words("%1 could not be captured. No contact sheet was made. %2").arg(frameLabel(frame), problem);
            return {};
        }
        if (image.size() != tile)
            image = image.scaled(tile, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (image.isNull()) {
            issue = words("There is not enough memory to make this contact sheet.");
            return {};
        }
        QPoint const origin(gutter + (int(n) % columns) * (cellWidth + gutter),
                            gutter + (int(n) / columns) * (cellHeight + gutter));
        // Replace only the image rectangle so the source alpha stays in the PNG.
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(origin + QPoint((cellWidth - tile.width()) / 2, 0), image);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.drawText(QRect(origin + QPoint(0, tile.height()), QSize(cellWidth, captionHeight)),
                         Qt::AlignCenter, frameLabel(frame));
    }
    painter.end();
    return sheet;
}

class SheetButton final : public QToolButton {
public:
    SheetButton(QWidget& parent, Canvas& canvas) : QToolButton(&parent), m_canvas(&canvas)
    {
        canvas.installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == m_canvas && event->type() == QEvent::FocusIn)
            placeTabStop();
        return QToolButton::eventFilter(object, event);
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::Show)
            QTimer::singleShot(0, this, [this] { placeTabStop(); });
        if (hasFocus() && isEnabled() && event->type() == QEvent::ShortcutOverride) {
            auto* const key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
                key->accept();
                return true;
            }
        }
        return QToolButton::event(event);
    }

private:
    void placeTabStop()
    {
        // The Camera title moves along with the Camera into a float. Ignore hidden and non-tab
        // entries in that host's chain and add only this stop before the editable viewport.
        if (!m_canvas || !isVisible() || m_canvas->window() != window())
            return;
        QWidget* prior = m_canvas->previousInFocusChain();
        while (prior != m_canvas && !(prior->isVisible() && prior->isEnabled() && (prior->focusPolicy() & Qt::TabFocus)))
            prior = prior->previousInFocusChain();
        if (prior != this && prior != m_canvas)
            QWidget::setTabOrder(prior, this);
    }

    QPointer<Canvas> const m_canvas;
};

class SheetSurface final : public QWidget {
public:
    explicit SheetSurface(QWidget* parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("CameraContactSheetRaster"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setAccessibleName(words("Aligned Camera frame thumbnails"));
        QImage square(16, 16, QImage::Format_RGB32);
        square.fill(QColor(79, 85, 96));
        QPainter painter(&square);
        painter.fillRect(0, 0, 8, 8, QColor(60, 65, 75));
        painter.fillRect(8, 8, 8, 8, QColor(60, 65, 75));
        painter.end();
        m_checker = QBrush(square);
    }

    void setSheet(QImage const& image)
    {
        m_image = image;
        fit();
    }

    void fit()
    {
        setMinimumHeight(std::max(74, fitted().height()));
        update();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        fit();
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().brush(QPalette::Base));
        if (m_image.isNull()) {
            painter.setPen(palette().color(QPalette::Text));
            painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap,
                words("Capture the chosen frames to see the sheet."));
            return;
        }
        QSize const size = fitted();
        QRect const target(QPoint((width() - size.width()) / 2, 0), size);
        painter.fillRect(target, m_checker);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, m_image);
    }

private:
    QSize fitted() const
    {
        if (m_image.isNull())
            return {};
        int const wide = std::min(std::max(1, width()), m_image.width());
        return {wide, qRound(double(m_image.height()) * wide / m_image.width())};
    }

    QImage m_image;
    QBrush m_checker;
};

#ifdef Q_OS_WIN
namespace Local = local_files_windows;

struct SourcePin {
    Local::Directory root;
    Local::Handle file;
    Local::Stamp stamp;
};

std::optional<SourcePin> pinSource(QString const& filename)
{
    auto path = Local::absolute(filename);
    if (!path || path->parts.size() < 2 || !path->parts.last().endsWith(u".ecl", Qt::CaseInsensitive))
        return {};
    QString const leaf = path->parts.takeLast();
    auto folder = Local::directory(*path);
    if (!folder)
        return {};
    auto file = Local::openAt(folder->leaf(), leaf, false, 0);
    auto const info = Local::inspect(file, false);
    if (!info)
        return {};
    return SourcePin{std::move(*folder), std::move(file), *info};
}

struct TemporaryPng {
    Local::Handle file;
    bool published = false;
    ~TemporaryPng()
    {
        if (!published && file) {
            FILE_DISPOSITION_INFO discard{TRUE};
            SetFileInformationByHandle(file.ptr, FileDispositionInfo, &discard, sizeof discard);
        }
    }
};

bool writeSheet(QImage const& sheet, QString const& filename, QString const& source,
                Local::Stamp const& captured, std::function<bool()> const& current, QString& error)
{
    auto const fail = [&](char const* message) { error = words(message); return false; };
    auto const input = pinSource(source);
    if (!input || input->stamp != captured || !current())
        return fail("The source scene changed or is unavailable. No PNG was written.");
    auto target = Local::absolute(filename);
    if (!target || target->parts.size() < 2 || target->parts.last().size() <= 4
        || !target->parts.last().endsWith(u".png", Qt::CaseInsensitive))
        return fail("Enter a full path to a new .png file inside an existing local Windows folder.");
    QString const leaf = target->parts.takeLast();
    auto const destination = Local::directory(*target, FILE_TRAVERSE | FILE_ADD_FILE);
    if (!destination)
        return fail("Choose an existing writable local Windows NTFS folder without links.");
    if (std::find(destination->ids.cbegin(), destination->ids.cend(), input->root.identity()) != destination->ids.cend())
        return fail("Choose a destination outside the source scene's folder.");
    if (!Local::absent(destination->leaf(), leaf))
        return fail("That name already exists or is unavailable. No file was replaced.");

    QByteArray encoded;
    QBuffer buffer(&encoded);
    if (!buffer.open(QIODevice::WriteOnly) || !sheet.save(&buffer, "PNG")
        || encoded.isEmpty() || encoded.size() > 8 * 1024 * 1024)
        return fail("The contact sheet could not be encoded as a bounded PNG.");
    QString const name = QStringLiteral(".eclipse-contact-") + QUuid::createUuid().toString(QUuid::Id128);
    if (target->text().size() + 1 + name.size() > Local::maxPath)
        return fail("Choose a shorter existing parent folder for the PNG.");
    TemporaryPng stage{Local::openAt(destination->leaf(), name, false, DELETE | FILE_WRITE_DATA, 0, FILE_CREATE)};
    auto const staged = Local::inspect(stage.file, false);
    DWORD written = 0;
    if (!staged || !WriteFile(stage.file.ptr, encoded.constData(), DWORD(encoded.size()), &written, nullptr)
        || written != DWORD(encoded.size()) || !FlushFileBuffers(stage.file.ptr))
        return fail("Could not write the contact sheet. No PNG was published.");
    auto const final = Local::inspect(stage.file, false);
    auto const sourceNow = Local::inspect(input->file, false);
    auto const parentNow = Local::directory(*target);
    if (!final || final->id != staged->id || final->size != quint64(encoded.size())
        || !sourceNow || *sourceNow != captured || !parentNow || parentNow->ids != destination->ids || !current())
        return fail("The scene or destination changed. No PNG was published.");
    stage.published = Local::renameNewAt(stage.file, destination->leaf(), leaf);
    if (!stage.published)
        return fail("The new PNG could not be published. Existing files were not replaced.");
    return true;
}
#endif

class ContactDialog final : public QDialog {
public:
    ContactDialog(QWidget& owner, Document const& document, QString const& source, std::function<bool()> current)
        : QDialog(&owner), m_document(document), m_source(source), m_current(std::move(current)),
          m_available(document.scene().frameCount())
    {
        setObjectName(QStringLiteral("CameraContactSheetDialog"));
        setWindowTitle(words("Camera Frame Contact Sheet"));
        setWindowModality(Qt::ApplicationModal);
        setAttribute(Qt::WA_DeleteOnClose);
        auto* const layout = new QVBoxLayout(this);
        layout->addWidget(plain(this, words("Enter 2–12 distinct scene frame numbers, in the order to show them. "
            "The sheet uses the scene's rendered Camera output, not overlays. Checkerboard in the preview shows transparency.")));
        auto* const choices = new QHBoxLayout;
        auto* const framePrompt = plain(this, words("&Frames:"));
        m_frames = new QLineEdit(this);
        m_frames->setObjectName(QStringLiteral("CameraContactSheetFrames"));
        m_frames->setAccessibleName(words("Displayed scene frame numbers"));
        m_frames->setPlaceholderText(words("For example: 1, 5, 12"));
        framePrompt->setBuddy(m_frames);
        m_capture = button(words("Capture Frames"), "CameraContactSheetCapture");
        choices->addWidget(framePrompt);
        choices->addWidget(m_frames, 1);
        choices->addWidget(m_capture);
        layout->addLayout(choices);

        auto* const area = new QScrollArea(this);
        area->setObjectName(QStringLiteral("CameraContactSheetScroll"));
        area->setWidgetResizable(true);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        area->setFocusPolicy(Qt::StrongFocus);
        area->setAccessibleName(words("Scroll the Camera contact sheet"));
        area->setMinimumSize(104, 90);
        m_preview = new SheetSurface(area);
        area->setWidget(m_preview);
        layout->addWidget(area, 1);

        m_summary = plain(this, {}, "CameraContactSheetSummary");
        layout->addWidget(m_summary);
        auto* const pathLabel = plain(this, words("New &PNG filename (full local path)"));
        m_output = new QLineEdit(this);
        m_output->setObjectName(QStringLiteral("CameraContactSheetPath"));
        m_output->setAccessibleName(words("Full path to a new contact sheet PNG"));
        pathLabel->setBuddy(m_output);
        layout->addWidget(pathLabel);
        layout->addWidget(m_output);
        m_notice = plain(this, {}, "CameraContactSheetNotice");
        layout->addWidget(m_notice);
        auto* const footer = new QDialogButtonBox(QDialogButtonBox::Close, this);
        m_save = footer->addButton(words("Save PNG"), QDialogButtonBox::ActionRole);
        m_save->setObjectName(QStringLiteral("CameraContactSheetSave"));
        m_save->setAutoDefault(false);
        footer->button(QDialogButtonBox::Close)->setAutoDefault(false);
        layout->addWidget(footer);
        connect(footer, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(m_capture, &QPushButton::clicked, this, [this, area] {
            capture();
            area->verticalScrollBar()->setValue(0);
        });
        connect(m_save, &QPushButton::clicked, this, [this] { save(); });
        connect(m_output, &QLineEdit::textChanged, this, [this] { updateSave(); });
        connect(m_frames, &QLineEdit::textChanged, this, [this] {
            if (m_stale)
                return;
            if (!m_sheet.isNull())
                m_notice->setText(words("Frame numbers changed. Capture the new selection before saving."));
            clearSheet();
        });
        clearSheet();
        QRect const work = owner.screen()->availableGeometry().adjusted(12, 12, -12, -16);
        resize(QSize(720, 555).boundedTo(work.size()));
        move(work.center() - QPoint(width() / 2, height() / 2));
        m_frames->setFocus();
    }

    QString const& published() const { return m_published; }
    bool closedWhileActive() const { return m_activeClose; }

    void done(int result) override
    {
        m_activeClose = isActiveWindow();
        QDialog::done(result);
    }

    void invalidate()
    {
        m_stale = true;
        clearSheet();
        m_frames->setEnabled(false);
        m_output->setEnabled(false);
        m_capture->setEnabled(false);
        m_notice->setText(words("The active scene, view or transport changed. Close and reopen the contact sheet."));
    }

private:
    QPushButton* button(QString const& text, char const* name)
    {
        auto* const result = new QPushButton(text, this);
        result->setObjectName(QLatin1String(name));
        result->setAutoDefault(false);
        return result;
    }

    void clearSheet()
    {
        m_sheet = {};
        m_preview->setSheet(m_sheet);
        m_summary->setText(words("Scene frames: 1–%1. No frames are selected automatically.").arg(m_available));
        m_preview->setAccessibleDescription({});
#ifdef Q_OS_WIN
        m_sourceStamp.reset();
#endif
        updateSave();
    }

    void updateSave()
    {
#ifdef Q_OS_WIN
        m_save->setEnabled(!m_stale && !m_sheet.isNull() && m_sourceStamp && !m_output->text().isEmpty());
#else
        m_save->setEnabled(false);
#endif
    }

    bool current()
    {
        if (!m_stale && m_current())
            return true;
        invalidate();
        return false;
    }

    void capture()
    {
        if (!current())
            return;
        clearSheet();
        auto const frames = framesFor(m_frames->text(), m_available);
        if (frames.isEmpty()) {
            m_notice->setText(words("Enter 2–12 different numbers from 1 to %1, separated by commas.").arg(m_available));
            return;
        }
#ifdef Q_OS_WIN
        auto const source = pinSource(m_source); // Check only the saved manifest's identity; do not read it.
#endif
        QString issue;
        QImage rendered = makeSheet(m_document.scene(), frames, font(), issue);
        if (rendered.isNull()) {
            m_notice->setText(issue);
            return;
        }
        if (!current())
            return;
        m_sheet = std::move(rendered);
        m_preview->setSheet(m_sheet);
        QStringList labels;
        for (int frame : frames)
            labels.append(QString::number(frame + 1));
        QString const order = words("Frames: %1").arg(labels.join(QStringLiteral(", ")));
        m_summary->setText(order);
        m_preview->setAccessibleDescription(order);
#ifdef Q_OS_WIN
        if (source)
            m_sourceStamp = source->stamp;
        m_notice->setText(m_sourceStamp ? words("Frozen Camera output with authored paper. PNG keeps the image transparency.")
            : words("Preview ready. Saving a PNG requires a scene in an ordinary local Windows folder."));
#else
        m_notice->setText(words("Preview ready. PNG export currently requires a local Windows NTFS folder."));
#endif
        updateSave();
    }

    void save()
    {
#ifdef Q_OS_WIN
        if (!current() || !m_save->isEnabled() || m_sheet.isNull() || !m_sourceStamp)
            return;
        QString issue;
        if (!writeSheet(m_sheet, m_output->text(), m_source, *m_sourceStamp, m_current, issue)) {
            m_notice->setText(issue);
            return;
        }
        m_published = m_output->text();
        accept();
#endif
    }

    Document const& m_document;
    QString const m_source;
    std::function<bool()> const m_current;
    int const m_available;
    QImage m_sheet;
    QString m_published;
#ifdef Q_OS_WIN
    std::optional<Local::Stamp> m_sourceStamp;
#endif
    QLineEdit* m_frames = nullptr;
    QLineEdit* m_output = nullptr;
    QPushButton* m_capture = nullptr;
    QPushButton* m_save = nullptr;
    QLabel* m_summary = nullptr;
    QLabel* m_notice = nullptr;
    SheetSurface* m_preview = nullptr;
    bool m_stale = false;
    bool m_activeClose = false;
};
} // namespace

void MainWindow::addCameraContactSheet(QWidget& context, QHBoxLayout& row)
{
    auto* const button = new SheetButton(context, *m_canvas);
    button->setObjectName(QStringLiteral("CameraFrameContactSheet"));
    button->setProperty("viewUtility", true);
    button->setText(tr("Contact Sheet"));
    button->setToolTip(tr("Camera Frame Contact Sheet"));
    button->setAccessibleName(tr("Camera Frame Contact Sheet"));
    button->setAccessibleDescription(tr("Review a chosen set of rendered scene frames without moving the playhead."));
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::TabFocus); // A pointer activation must not first leave an unfinished editor.
    button->setFixedHeight(20);
    row.addWidget(button, 0, Qt::AlignRight | Qt::AlignVCenter);
    connect(m_canvas, &Canvas::drawingViewChanged, button, [button](bool drawing) { button->setVisible(!drawing); });
    button->setVisible(!m_canvas->drawingView());

    auto const block = [this]() -> QString {
        if (m_playTimer.isActive() || m_shuttleTimer.isActive() || m_mini || (m_shuttle && m_shuttle->isSliderDown()))
            return tr("Pause playback or stop shuttling before making a Camera contact sheet.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel Camera or Drawing text before making a contact sheet.");
        if (m_timeline->hasPendingEntry() || (m_xsheet && m_xsheet->hasPendingEntry()))
            return tr("Finish or cancel the Timeline or Xsheet entry before making a contact sheet.");
        if ((m_canvas && m_canvas->planeInputActive()) || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish the drawing gesture before making a contact sheet.");
        if (m_dbReadOnly || !m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            return tr("Return to the standalone scene before making a contact sheet.");
        if (m_canvas->drawingView() || m_canvas->viewMode() != Canvas::ViewNormal)
            return tr("Return to the normal Camera view before making a contact sheet.");
        return {};
    };
    connect(button, &QToolButton::clicked, this, [this, button, block] {
        if (m_reviewingCameraContactSheet || QApplication::activeModalWidget() || QApplication::activePopupWidget()
            || button->visibleRegion().isEmpty())
            return;
        auto const feedback = [this, button](QString const& message) {
            statusBar()->showMessage(message, 6500);
            if (button->window() != this)
                QToolTip::showText(button->mapToGlobal(QPoint(0, button->height())), message, button);
        };
        if (QString const issue = block(); !issue.isEmpty()) {
            feedback(issue);
            return;
        }
        QWidget* const prior = QApplication::focusWidget();
        if (qobject_cast<QLineEdit*>(prior) || qobject_cast<QPlainTextEdit*>(prior) || qobject_cast<QTextEdit*>(prior)) {
            feedback(tr("Leave the focused field before making a contact sheet so its edit stays in place."));
            return;
        }
        QPointer<QWidget> const origin(button), owner(button->window());
        QPointer<QWidget> const focus(prior && prior->window() == owner ? prior : button);
        QPointer<Document> const document(m_document);
        QString const path = m_path;
        QSize const size(m_document->scene().width, m_document->scene().height);
        int const position = frame(), length = m_document->scene().frameCount();
        auto const current = [this, origin, owner, document, path, size, position, length, block] {
            return origin && owner && origin->window() == owner && !origin->visibleRegion().isEmpty()
                && document && document == m_document && path == m_path && frame() == position
                && QSize(document->scene().width, document->scene().height) == size
                && document->scene().frameCount() == length && block().isEmpty();
        };
        auto* const dialog = new ContactDialog(*owner, *document, path, current);
        connect(document, &Document::changed, dialog, &ContactDialog::invalidate);
        connect(document, &Document::resetDone, dialog, &ContactDialog::invalidate);
        connect(document, &Document::levelChanged, dialog, &ContactDialog::invalidate);
        connect(document->undoStack(), &QUndoStack::indexChanged, dialog, &ContactDialog::invalidate);
        connect(m_timeline, &Timeline::currentCellChanged, dialog, [dialog, current] {
            if (!current())
                dialog->invalidate();
        });
        connect(m_canvas, &Canvas::drawingViewChanged, dialog, [dialog](bool on) {
            if (on)
                dialog->invalidate();
        });
        if (auto* const play = m_actions->action(QStringLiteral("PlayToggle")))
            connect(play, &QAction::toggled, dialog, [dialog](bool playing) {
                if (playing)
                    dialog->invalidate();
            });
        connect(button, &QObject::destroyed, dialog, &ContactDialog::invalidate);

        m_reviewingCameraContactSheet = true;
        auto const restore = std::make_shared<bool>(false);
        connect(dialog, &QDialog::finished, this, [this, dialog, restore](int result) {
            *restore = dialog->closedWhileActive();
            if (result == QDialog::Accepted && !dialog->published().isEmpty())
                statusBar()->showMessage(tr("Camera contact sheet saved to %1. The scene was not saved.")
                    .arg(QDir::toNativeSeparators(dialog->published())), 6500);
        });
        connect(dialog, &QObject::destroyed, this, [this, origin, owner, focus, restore] {
            m_reviewingCameraContactSheet = false;
            if (!*restore || !origin || !owner || !focus)
                return;
            QTimer::singleShot(0, focus, [origin, owner, focus] {
                if (!origin || !owner || !focus || origin->window() != owner || focus->window() != owner
                    || !focus->isEnabled() || focus->visibleRegion().isEmpty() || QApplication::activeModalWidget()
                    || QApplication::applicationState() != Qt::ApplicationActive)
                    return;
                auto* const active = QApplication::activeWindow();
                if (active && active != owner)
                    return;
                if (!active)
                    owner->activateWindow();
                focus->setFocus(Qt::OtherFocusReason);
            });
        });
        dialog->show();
    });
}
