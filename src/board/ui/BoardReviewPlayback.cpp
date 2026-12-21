// Eclipse - a bounded, picture-only review pass. Never use BoardPlayback to advance it.
#include "board/ui/BoardReviewPlayback.h"

#include "board/model/BoardDocument.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/export/BoardClosedPictureArt.h"
#include "board/ui/export/BoardRender.h"
#include "board/ui/export/BoardReviewIllustrations.h"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QIdentityProxyModel>
#include <QLabel>
#include <QListView>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <utility>

namespace {
constexpr int maxPanels = 12;
constexpr int maxFrames = 600;
constexpr qint64 artworkBudget = 64 * 1024 * 1024;

QString tr(char const* text) { return QCoreApplication::translate("BoardReviewPlayback", text); }

QLabel* plain(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

// A separate check state on the currently filtered rows. Merely focusing, highlighting
// or browsing them doesn't include a panel or change the parent's single-row selection.
class Checks final : public QIdentityProxyModel {
public:
    using QIdentityProxyModel::QIdentityProxyModel;
    QVariant data(QModelIndex const& at, int role) const override
    {
        if (at.isValid() && role == Qt::CheckStateRole)
            return m_checked.contains(at.row()) ? Qt::Checked : Qt::Unchecked;
        return QIdentityProxyModel::data(at, role);
    }
    Qt::ItemFlags flags(QModelIndex const& at) const override
    {
        auto const inherited = QIdentityProxyModel::flags(at);
        return at.isValid() ? inherited | Qt::ItemIsUserCheckable : inherited;
    }
    bool setData(QModelIndex const& at, QVariant const& value, int role) override
    {
        if (!at.isValid() || role != Qt::CheckStateRole)
            return false;
        bool const checked = value.toInt() == Qt::Checked;
        if (checked == m_checked.contains(at.row()))
            return false;
        if (checked)
            m_checked.insert(at.row());
        else
            m_checked.remove(at.row());
        emit dataChanged(at, at, {Qt::CheckStateRole});
        return true;
    }
    QSet<int> const& checked() const { return m_checked; }

private:
    QSet<int> m_checked;
};

struct Segment {
    int row;
    int at;
    int skipped;
    int fade;
};

struct Pass {
    QVector<Segment> segments;
    int frames = 0;
};

class ReviewPicture final : public QWidget {
public:
    explicit ReviewPicture(QWidget* parent) : QWidget(parent) { setMinimumSize(100, 100); }
    void showImage(QImage image = {})
    {
        m_image = std::move(image);
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().mid());
        if (m_image.isNull())
            return;
        QSize const fitted = m_image.size().scaled(size(), Qt::KeepAspectRatio);
        QRect const target(QPoint((width() - fitted.width()) / 2, (height() - fitted.height()) / 2), fitted);
        painter.fillRect(target, QColor(238, 238, 238));
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, m_image);
    }
private:
    QImage m_image;
};

QString artworkProblem(BoardProject const& project, QVector<BoardSpan> const& spans, Pass const& pass)
{
    QSet<int> needed;
    for (auto const& segment : pass.segments) {
        needed.insert(segment.row);
        // The real incoming dissolve always uses the preceding original panel,
        // not an unrelated preceding checked panel from this private pass.
        if (segment.fade > 1)
            needed.insert(segment.row - 1);
    }
    auto ordered = needed.values();
    std::sort(ordered.begin(), ordered.end());
    qint64 remaining = artworkBudget;
    for (int row : ordered) {
        if (row < 0 || row >= spans.size())
            return tr("An incoming dissolve has no original preceding panel. Playback is unavailable.");
        auto const& span = spans[row];
        auto const& panel = project.shots[span.shot].panels[span.panel];
        qint64 const weight = BoardDocument::panelPickupWeight(panel);
        if (weight < 0 || weight > remaining)
            return tr("Scene %1, panel %2 exceeds the artwork limit. Check fewer panels.").arg(span.shot + 1).arg(span.panel + 1);
        remaining -= weight;
        if (!board_closed_picture::supported(panel)
            || !std::all_of(panel.camera.cbegin(), panel.camera.cend(), [](BoardCameraKey const& key) {
                return BoardCamera::valid(key.pose);
            }))
            return tr("Scene %1, panel %2 uses unsupported artwork or camera data. This also applies to panels used by a dissolve.")
                .arg(span.shot + 1).arg(span.panel + 1);
    }
    return {};
}
} // namespace

void board_review_playback::show(QDialog& parent, QWidget& source, QAbstractItemModel& rows, BoardDocument const& document,
                                 BoardPlayback const& mainTransport, std::function<int(QModelIndex const&)> const& sourceRow,
                                 std::function<bool()> const& current)
{
    if (!current() || mainTransport.playing() || rows.rowCount() == 0)
        return;
    auto const& project = document.project();
    auto const spans = project.spans();
    QSize const imageSize = board_review_art::imageSize(project);

    QDialog dialog(&parent);
    dialog.setObjectName(QStringLiteral("BoardReviewPlaybackDialog"));
    dialog.setWindowTitle(tr("Review Playback"));
    auto* const layout = new QVBoxLayout(&dialog);
    layout->addWidget(plain(tr("Silent preview. Check panels to play them in board order. "
                               "Unchecked holds are skipped; a dissolve can show the original preceding panel."), &dialog));
    auto* const list = new QListView(&dialog);
    list->setObjectName(QStringLiteral("BoardReviewPlaybackList"));
    list->setAccessibleName(tr("Panels available from the current Review filter"));
    list->setAccessibleDescription(tr("Use Space to check a row. Highlighting a row does not include it."));
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setUniformItemSizes(true);
    list->setMinimumSize(142, 100);
    auto* const model = new Checks(list);
    model->setSourceModel(&rows);
    list->setModel(model);
    auto* const picture = new ReviewPicture(&dialog);
    picture->setObjectName(QStringLiteral("BoardReviewPlaybackPicture"));
    picture->setAccessibleName(tr("Silent storyboard picture"));
    auto* const body = new QHBoxLayout;
    body->addWidget(list, 2);
    body->addWidget(picture, 3);
    layout->addLayout(body, 1);

    auto* const position = plain({}, &dialog);
    position->setObjectName(QStringLiteral("BoardReviewPlaybackPosition"));
    layout->addWidget(position);
    auto* const slider = new QSlider(Qt::Horizontal, &dialog);
    slider->setObjectName(QStringLiteral("BoardReviewPlaybackFrame"));
    slider->setAccessibleName(tr("Frame in this review pass"));
    slider->setToolTip(tr("Scrub only this preview. The storyboard playhead stays where it is."));
    layout->addWidget(slider);
    auto* const status = plain({}, &dialog);
    status->setObjectName(QStringLiteral("BoardReviewPlaybackStatus"));
    auto* const footer = new QHBoxLayout;
    footer->addWidget(status, 1);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const play = buttons->addButton(tr("Play"), QDialogButtonBox::ActionRole);
    play->setObjectName(QStringLiteral("BoardReviewPlaybackPlay"));
    auto* const restart = buttons->addButton(tr("Restart"), QDialogButtonBox::ActionRole);
    restart->setObjectName(QStringLiteral("BoardReviewPlaybackRestart"));
    restart->setToolTip(tr("Return to the first checked frame without moving the storyboard playhead."));
    for (auto* button : {play, restart, buttons->button(QDialogButtonBox::Close)})
        button->setAutoDefault(false);
    footer->addWidget(buttons);
    layout->addLayout(footer);

    Pass pass;
    std::optional<BoardRender> render;
    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    timer.setInterval(4);
    QElapsedTimer clock;
    int cursor = 0, origin = 0;
    bool ended = false;
    QObject scope; // Disconnect local captures before the controls are destroyed.
    auto close = [&] { timer.stop(); dialog.reject(); };
    auto live = [&] {
        if (current() && !mainTransport.playing())
            return true;
        close();
        return false;
    };
    auto pause = [&](QString const& state) {
        timer.stop();
        play->setText(tr("Play"));
        status->setText(state);
    };
    auto failure = [&](QString const& issue) {
        pause(issue);
        render.reset();
        picture->showImage();
        position->clear();
        restart->setEnabled(false);
        slider->setEnabled(false);
        play->setEnabled(false);
    };
    auto rebuild = [&] {
        if (!live())
            return;
        pause(tr("Check panels, then press Play."));
        render.reset();
        picture->showImage();
        position->clear();
        restart->setEnabled(false);
        slider->setEnabled(false);
        play->setEnabled(false);
        pass = {};
        cursor = 0;
        ended = false;
        if (model->checked().isEmpty())
            return;
        if (model->checked().size() > maxPanels) {
            status->setText(tr("Check at most %1 panels.").arg(maxPanels));
            return;
        }
        if (imageSize.isEmpty() || spans.isEmpty()) {
            status->setText(tr("The storyboard has no supported picture format."));
            return;
        }
        auto picked = model->checked().values();
        std::sort(picked.begin(), picked.end());
        Pass selected;
        int lastEnd = 0, lastRow = -1;
        for (int row : picked) {
            int const index = sourceRow(model->mapToSource(model->index(row, 0)));
            if (index <= lastRow || index >= spans.size()) {
                close();
                return;
            }
            auto const& span = spans[index];
            if (span.length < 1 || span.length > maxFrames - selected.frames) {
                status->setText(tr("Check panels totaling at most %1 frames.").arg(maxFrames));
                return;
            }
            int const fade = span.shot > 0 && span.panel == 0 ? std::min(span.length, project.shots[span.shot].dissolve) : 0;
            selected.segments.append({index, selected.frames, span.start - lastEnd, fade});
            selected.frames += span.length;
            lastEnd = span.start + span.length;
            lastRow = index;
        }
        pass = std::move(selected);
        position->setText(tr("Checked panels: %1. Playback frames: %2. Frames not scheduled: %3.")
            .arg(pass.segments.size()).arg(pass.frames).arg(spans.last().start + spans.last().length - pass.frames));
        play->setEnabled(true);
    };
    auto showFrame = [&](int index) {
        if (!live() || !render)
            return false;
        auto const after = std::upper_bound(pass.segments.cbegin(), pass.segments.cend(), index,
            [](int frame, Segment const& entry) { return frame < entry.at; });
        auto const& segment = *(after - 1);
        auto const& span = spans[segment.row];
        int const local = index - segment.at;
        int const absolute = span.start + local;
        auto image = render->frame(absolute, imageSize, Qt::transparent, false);
        if (image.isNull()) {
            failure(tr("Could not preview the selected artwork. The storyboard has not changed."));
            return false;
        }
        QString text = tr("Frame %1  |  Scene %2, Panel %3  |  Segment %4/%5\nPanel frame %6/%7  |  Skipped before this segment: %8")
            .arg(BoardFrameNumbers::display(project.startFrame, absolute)).arg(span.shot + 1).arg(span.panel + 1)
            .arg(after - pass.segments.cbegin()).arg(pass.segments.size()).arg(local + 1).arg(span.length).arg(segment.skipped);
        if (local + 1 < segment.fade) {
            auto const& before = spans[segment.row - 1];
            text += tr("\nIncoming dissolve from Scene %1, Panel %2.").arg(before.shot + 1).arg(before.panel + 1);
        } else {
            text += tr("\nNo incoming dissolve on this frame.");
        }
        position->setText(text);
        picture->showImage(std::move(image));
        QSignalBlocker const setting(slider);
        slider->setValue(index);
        cursor = index;
        return true;
    };
    auto start = [&] {
        origin = cursor;
        clock.start();
        timer.start();
        play->setText(tr("Pause"));
        status->setText(tr("Playing silently."));
    };

    QObject::connect(model, &QAbstractItemModel::dataChanged, &scope, rebuild);
    QObject::connect(play, &QPushButton::clicked, &scope, [&] {
        if (!live() || pass.frames == 0)
            return;
        if (timer.isActive()) {
            pause(tr("Paused."));
            return;
        }
        if (!render) {
            if (QString const problem = artworkProblem(project, spans, pass); !problem.isEmpty()) {
                failure(problem);
                return;
            }
            render.emplace(project);
            {
                QSignalBlocker const setting(slider);
                slider->setRange(0, pass.frames - 1);
                slider->setEnabled(pass.frames > 1);
            }
            restart->setEnabled(true);
            if (!showFrame(0))
                return;
        } else if (ended && !showFrame(0)) {
            return;
        }
        ended = false;
        start();
    });
    QObject::connect(restart, &QPushButton::clicked, &scope, [&] {
        if (!showFrame(0))
            return;
        ended = false;
        if (timer.isActive())
            start();
        else
            pause(tr("Paused at the first checked frame."));
    });
    QObject::connect(slider, &QSlider::valueChanged, &scope, [&](int index) {
        ended = false;
        if (showFrame(index))
            pause(tr("Paused."));
    });
    QObject::connect(&timer, &QTimer::timeout, &scope, [&] {
        if (!live())
            return;
        qint64 const at = origin + qint64(double(clock.nsecsElapsed()) * project.fps / 1e9);
        int const frame = int(std::min<qint64>(at, pass.frames - 1));
        if (frame != cursor && !showFrame(frame))
            return;
        if (at >= pass.frames) {
            ended = true;
            pause(tr("End of checked panels."));
        }
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &scope, close);
    QObject::connect(&dialog, &QDialog::finished, &timer, &QTimer::stop);
    QObject::connect(&parent, &QDialog::finished, &scope, close);
    QObject::connect(&source, &QObject::destroyed, &scope, close);
    if (auto* const dock = qobject_cast<QDockWidget*>(source.parentWidget()))
        QObject::connect(dock, &QDockWidget::visibilityChanged, &scope, [&](bool shown) { if (!shown) close(); });
    QObject::connect(&rows, &QAbstractItemModel::modelAboutToBeReset, &scope, close);
    QObject::connect(&document, &BoardDocument::projectAboutToReset, &scope, close);
    QObject::connect(&document, &BoardDocument::projectChanged, &scope, close);
    QObject::connect(&document, &BoardDocument::panelReviewStatusChanged, &scope, close);
    QObject::connect(&document, &BoardDocument::panelReviewNoteChanged, &scope, close);
    QObject::connect(&document, &BoardDocument::panelReviewCuesChanged, &scope, close);
    QObject::connect(&mainTransport, &BoardPlayback::playingChanged, &scope, [&](bool playing) { if (playing) close(); });
    QObject::connect(&mainTransport, &BoardPlayback::frameChanged, &scope, [&] { live(); });

    QRect const area = source.screen()->availableGeometry().adjusted(12, 12, -12, -16);
    dialog.resize(QSize(740, 515).boundedTo(area.size()));
    dialog.move(area.center() - QPoint(dialog.width() / 2, dialog.height() / 2));
    list->setFocus();
    rebuild();
    if (current() && !mainTransport.playing())
        dialog.exec();
}
