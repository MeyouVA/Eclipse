// Eclipse - an independent silent timing audition; no source transport or file I/O.
#include "board/ui/BoardTimingAudition.h"

#include "board/model/BoardDocument.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/export/BoardClosedPictureArt.h"
#include "board/ui/export/BoardRender.h"
#include "board/ui/export/BoardReviewIllustrations.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {
QString text(char const* value) { return QCoreApplication::translate("BoardTimingAudition", value); }

QLabel* label(QWidget* parent, char const* name, QString const& words = {})
{
    auto* const result = new QLabel(words, parent);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setObjectName(QLatin1String(name));
    return result;
}

QVector<int> boundaries(QVector<int> const& holds)
{
    QVector<int> ends;
    int end = 0; // At most eight holds, each no longer than maxTimingHold.
    for (int hold : holds) {
        if (hold < 1 || hold > BoardDocument::maxTimingHold)
            return {};
        end += hold;
        ends.append(end);
    }
    return ends;
}
} // namespace

class BoardTimingAudition::Picture final : public QWidget {
public:
    explicit Picture(QWidget* host) : QWidget(host)
    {
        setObjectName(QStringLiteral("BoardTimingAuditionPicture"));
        setAccessibleName(text("Picture at this audition frame"));
        setMinimumHeight(76);
    }

    void setImage(QImage image = {})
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
        QSize const fits = m_image.size().scaled(size(), Qt::KeepAspectRatio);
        QRect const box(QPoint((width() - fits.width()) / 2, (height() - fits.height()) / 2), fits);
        painter.fillRect(box, QColor(238, 238, 238));
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(box, m_image);
    }

private:
    QImage m_image;
};

BoardTimingAudition::BoardTimingAudition(QWidget* parent)
    : QWidget(parent), m_mode(new QComboBox(this)), m_picture(new Picture(this)),
      m_position(label(this, "BoardTimingAuditionPosition")), m_state(label(this, "BoardTimingAuditionState")),
      m_slider(new QSlider(Qt::Horizontal, this)), m_play(new QPushButton(text("Play"), this))
{
    setObjectName(QStringLiteral("BoardTimingAuditionPage"));
    m_mode->setFocusPolicy(Qt::StrongFocus);
    m_mode->setObjectName(QStringLiteral("BoardTimingAuditionMode"));
    m_mode->setAccessibleName(text("Hold schedule for this audition"));
    m_mode->addItem(text("Original holds"));
    m_mode->addItem(text("Proposed holds"));
    m_play->setObjectName(QStringLiteral("BoardTimingAuditionPlay"));
    m_play->setAutoDefault(false);
    m_slider->setObjectName(QStringLiteral("BoardTimingAuditionFrame"));
    m_slider->setAccessibleName(text("Frame in this timing audition"));
    m_slider->setToolTip(text("Scrub the audition without moving the storyboard playhead."));

    auto* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* const tools = new QHBoxLayout;
    tools->addWidget(m_mode);
    tools->addWidget(m_play);
    tools->addStretch();
    layout->addLayout(tools);
    layout->addWidget(m_picture, 1);
    layout->addWidget(m_position);
    layout->addWidget(m_slider);
    layout->addWidget(m_state);

    m_tick.setTimerType(Qt::PreciseTimer);
    m_tick.setInterval(8);
    connect(&m_tick, &QTimer::timeout, this, &BoardTimingAudition::advance);
    connect(m_mode, &QComboBox::currentIndexChanged, this, [this] {
        pause(text("Silent preview. Play or scrub without changing the board."));
        showFrame(m_at);
    });
    connect(m_slider, &QSlider::valueChanged, this, [this](int at) {
        pause(text("Paused. The storyboard playhead did not move."));
        showFrame(at);
    });
    connect(m_play, &QPushButton::clicked, this, [this] {
        if (!live())
            return;
        if (m_tick.isActive()) {
            pause(text("Paused."));
            return;
        }
        if (m_at == m_original.last() - 1 && !showFrame(0))
            return;
        m_playFrom = m_at;
        m_clock.start();
        m_tick.start();
        m_play->setText(text("Pause"));
        m_state->setText(text("Playing silently. The storyboard is unchanged."));
    });
    clear();
}

bool BoardTimingAudition::begin(BoardDocument const& document, int shot, int first, int start,
                                QVector<int> const& original, QVector<int> const& proposed,
                                std::function<bool()> current, QString& issue)
{
    clear();
    auto const fail = [&](QString const& why) { issue = why; return false; };
    auto const review = document.inspectTimingPass(shot, first, int(original.size()));
    if (!review.issue.isEmpty())
        return fail(review.issue);
    auto const currentEnds = boundaries(original);
    auto const proposedEnds = boundaries(proposed);
    if (!current || !current() || review.holds != original || currentEnds.isEmpty() || currentEnds.size() != proposedEnds.size()
        || currentEnds.back() != proposedEnds.back())
        return fail(text("Balance the timing pass before starting an audition."));
    auto const& project = document.project();
    auto const pictures = board_review_art::imageSize(project);
    auto const timeline = project.timeline();
    if (pictures.isEmpty() || start < 0 || timeline.panelStart(shot, first) != start
        || qint64(start) + currentEnds.back() > timeline.length())
        return fail(text("The selected scene no longer has a supported picture range."));

    qint64 input = 64 * 1024 * 1024;
    for (int i = 0; i < original.size(); ++i) {
        auto const* const panel = document.panel(shot, first + i);
        int const at = start + (i == 0 ? 0 : currentEnds.at(i - 1));
        if (!panel || timeline.panelStart(shot, first + i) != at)
            return fail(text("The timed panels changed. Close this dialog and review the cut again."));
        qint64 const weight = BoardDocument::panelPickupWeight(*panel);
        if (weight < 0 || weight > input || !board_closed_picture::supported(*panel))
            return fail(text("Panel %1 has linked, unsupported or too much artwork for silent audition. The timing editor still works.")
                .arg(first + i + 1));
        input -= weight;
    }
    // The authoritative timing pass has a static camera at each panel's first frame and
    // no affected dissolve. One exact closed composite per panel serves both schedules.
    BoardRender render(project);
    QVector<QImage> frozen;
    for (int i = 0; i < original.size(); ++i) {
        int const at = start + (i == 0 ? 0 : currentEnds.at(i - 1));
        auto frame = render.frame(at, pictures, Qt::transparent, false, false);
        if (frame.size() != pictures)
            return fail(text("Could not draw panel %1. No timing was changed.").arg(first + i + 1));
        frozen.append(std::move(frame));
    }
    if (!current())
        return fail(text("The board changed before the audition could start."));
    m_current = std::move(current);
    m_frames = std::move(frozen);
    m_original = currentEnds;
    m_proposed = proposedEnds;
    m_shot = shot;
    m_first = first;
    m_start = start;
    m_offset = project.startFrame;
    m_fps = project.fps;
    {
        QSignalBlocker const lock(m_mode), range(m_slider);
        m_mode->setCurrentIndex(0);
        m_slider->setRange(0, currentEnds.back() - 1);
    }
    m_mode->setEnabled(true);
    m_slider->setEnabled(true);
    m_play->setEnabled(true);
    pause(text("Silent preview. Play or scrub without changing the board."));
    if (!showFrame(0))
        return fail(text("The board changed before the audition could start."));
    issue.clear();
    return true;
}

void BoardTimingAudition::focusFrame()
{
    // Give the first editing key to the local rail without making the entire
    // preview a compound focus widget that hides the earlier mode control.
    m_slider->setFocus(Qt::OtherFocusReason);
}

void BoardTimingAudition::clear()
{
    pause();
    m_current = {};
    m_frames.clear();
    m_original.clear();
    m_proposed.clear();
    m_visiblePanel = -1;
    m_at = 0;
    m_picture->setImage();
    m_position->clear();
    m_slider->setEnabled(false);
    m_mode->setEnabled(false);
    m_play->setEnabled(false);
}

bool BoardTimingAudition::live()
{
    if (!m_frames.isEmpty() && m_current && m_current())
        return true;
    clear();
    m_state->setText(text("The audition is no longer available. Return to timing."));
    return false;
}

bool BoardTimingAudition::showFrame(int index)
{
    if (!live())
        return false;
    auto const& ends = m_mode->currentIndex() == 0 ? m_original : m_proposed;
    index = std::clamp(index, 0, ends.back() - 1);
    int const row = int(std::upper_bound(ends.cbegin(), ends.cend(), index) - ends.cbegin());
    int const first = row == 0 ? 0 : ends.at(row - 1);
    QLocale const numbers;
    auto const display = [&](int relative) {
        return numbers.toString(BoardFrameNumbers::display(m_offset, qint64(m_start) + relative));
    };
    m_position->setText(text("Frame %1  |  Scene %2, Panel %3\nPanel frame %4/%5  |  Audition range %6 to %7")
        .arg(display(index), numbers.toString(m_shot + 1), numbers.toString(m_first + row + 1),
            numbers.toString(index - first + 1), numbers.toString(ends.at(row) - first), display(0), display(ends.back() - 1)));
    if (m_visiblePanel != row) {
        m_visiblePanel = row;
        m_picture->setImage(m_frames.at(row));
    }
    QSignalBlocker const snap(m_slider);
    m_slider->setValue(index);
    m_at = index;
    return true;
}

void BoardTimingAudition::pause(QString const& status)
{
    m_tick.stop();
    m_play->setText(text("Play"));
    m_state->setText(status);
}

void BoardTimingAudition::advance()
{
    if (!live())
        return;
    qint64 const elapsed = m_playFrom + qint64(double(m_clock.nsecsElapsed()) * m_fps / 1e9);
    int const target = int(std::min<qint64>(elapsed, m_original.back() - 1));
    if (target != m_at && !showFrame(target))
        return;
    if (elapsed >= m_original.back())
        pause(text("End of the audition. Play starts again at the first frame."));
}
