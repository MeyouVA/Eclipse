// Eclipse - preview and slip the project soundtrack without moving the picture.
#include "board/ui/BoardWindow.h"

#include "animation/ui/window/ElidedLabel.h"
#include "board/model/BoardSoundSlipSource.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollBar>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

class SlipSpinBox final : public QSpinBox {
public:
    using QSpinBox::QSpinBox;
    using QSpinBox::lineEdit;
};

class SlipWaveform final : public QWidget {
public:
    explicit SlipWaveform(QWidget* parent) : QWidget(parent)
    {
        setMinimumHeight(29);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void showPeaks(QVector<quint16> peaks, int marker)
    {
        m_peaks = std::move(peaks);
        m_marker = marker;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter paint(this);
        paint.fillRect(rect(), palette().base());
        paint.setPen(palette().mid().color());
        paint.drawRect(rect().adjusted(0, 0, -1, -1));
        if (m_peaks.isEmpty())
            return;
        int const mid = height() / 2;
        paint.drawLine(1, mid, width() - 2, mid);
        double const step = double(width() - 4) / double(m_peaks.size());
        QColor const ink = palette().text().color();
        for (int i = 0; i < m_peaks.size(); ++i) {
            int const left = 2 + int(i * step), right = 2 + int((i + 1) * step);
            int const peak = int(double(m_peaks[i]) * (mid - 3) / 32768.0 + 0.5);
            if (peak && right > left)
                paint.fillRect(left, mid - peak, std::max(1, right - left - 1), 2 * peak + 1, ink);
        }
        if (m_marker >= 0 && m_marker < m_peaks.size()) {
            paint.setPen(palette().highlight().color());
            int const marker = 2 + int(m_marker * step);
            paint.drawLine(marker, 1, marker, height() - 2);
        }
    }

private:
    QVector<quint16> m_peaks;
    int m_marker = -1;
};

QLabel* plain(QString const& text, QWidget* owner)
{
    auto* const label = new QLabel(text, owner);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

} // namespace

void BoardWindow::showSoundtrackSlip()
{
    if (QApplication::activeModalWidget())
        return;
    auto const notice = [this](QString const& text) {
        statusBar()->showMessage(text, 6500);
        if (m_timelineDock->isFloating())
            if (auto* const button = m_timelineDock->findChild<QToolButton*>(QStringLiteral("BoardSoundSlipButton"));
                button && !button->visibleRegion().isEmpty())
                QToolTip::showText(button->mapToGlobal(QPoint(0, button->height())), text, button);
    };
    auto const unavailable = [this]() -> QString {
        if (m_playback->playing())
            return tr("Pause playback before slipping the soundtrack.");
        if (m_stage->canvas()->textEntryActive())
            return tr("Use Go to Stage to finish or cancel the text before slipping the soundtrack.");
        if (m_captions->hasUncommittedPanelEdit() || m_captions->panelFieldHasFocus())
            return tr("Finish or cancel the pending panel field before slipping the soundtrack.");
        auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
        if (caption && m_captions->isAncestorOf(caption))
            return tr("Leave the caption field before slipping the soundtrack so unfinished input stays in its editor.");
        if (m_stage->canvas()->planeInputActive())
            return tr("Finish or cancel the drawing gesture before slipping the soundtrack.");
        return {};
    };
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }

    QString const path = m_document.path(), pack = m_document.packPath();
    auto const& board = m_document.project();
    BoardSound const clip = board.sound;
    if (path.isEmpty() || clip.asset.isEmpty())
        return;
    qint64 const storedEnd = qint64(clip.start) + clip.length;
    int const visibleEnd = int(std::min(qint64(m_timeline->length()), storedEnd));
    if (visibleEnd <= clip.start) {
        notice(tr("The soundtrack does not overlap the current storyboard."));
        return;
    }
    double const rate = board.fps;
    auto const source = BoardSoundSlipSource::read(board, path, true);
    if (!source.issue().isEmpty()) {
        notice(source.issue());
        return;
    }
    int const maximum = source.maximumOffset(clip.length, rate);
    if (maximum <= 0) {
        notice(tr("There are no spare whole source frames for this clip at its current duration."));
        return;
    }
    if (clip.sourceOffset > maximum) {
        notice(tr("The current source window is incomplete. Relink a complete WAV before slipping the soundtrack."));
        return;
    }

    auto const address = m_selected;
    int const frame = m_timeline->frame();
    auto const* span = m_timeline->spanAt(frame);
    if (!span || qMakePair(span->shot, span->panel) != address)
        return;
    int const localFrame = frame - span->start;
    int const first = std::clamp(frame - 12, clip.start, std::max(clip.start, visibleEnd - 25));
    int const count = std::min(25, visibleEnd - first);
    bool const inside = frame >= clip.start && frame < visibleEnd;
    int const marker = inside ? frame - first : -1;
    int const startFrame = board.startFrame;
    QLocale const locale;
    auto const number = [&](qint64 n) { return locale.toString(n); };
    auto const display = [&](qint64 raw) { return number(BoardFrameNumbers::display(startFrame, raw)); };
    auto const range = [&](int sourceOffset) {
        QString text = tr("Source frames %1 to %2").arg(number(qint64(sourceOffset) + 1), number(qint64(sourceOffset) + clip.length));
        if (inside)
            text += tr("; source frame %1 at the playhead.").arg(number(qint64(sourceOffset) + (frame - clip.start) + 1));
        else
            text += QLatin1Char('.');
        return text;
    };

    QWidget* const owner = m_timeline->window();
    QDialog dialog(owner);
    dialog.setObjectName(QStringLiteral("BoardSoundSlipDialog"));
    dialog.setWindowTitle(tr("Slip Soundtrack"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const track = new ElidedLabel(&dialog);
    track->setObjectName(QStringLiteral("BoardSoundSlipOwner"));
    track->setTextFormat(Qt::PlainText);
    track->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const title = clip.muted ? tr("Project soundtrack: %1 (muted)").arg(clip.name) : tr("Project soundtrack: %1").arg(clip.name);
    track->setFullText(title, QStringLiteral("<span>%1</span>").arg(title.toHtmlEscaped()), tr("Project soundtrack"), tr("Project soundtrack"));
    layout->addWidget(track);
    QString place = tr("Timeline frames %1 to %2 stay fixed (%3 frames). Only the source range changes.")
        .arg(display(clip.start), display(visibleEnd - 1), number(visibleEnd - clip.start));
    if (storedEnd > visibleEnd)
        place += tr(" The full %1-frame clip still extends to project frame %2.").arg(number(clip.length), display(storedEnd - 1));
    auto* const placement = plain(place, &dialog);
    placement->setObjectName(QStringLiteral("BoardSoundSlipPlacement"));
    layout->addWidget(placement);
    QString reference = inside ? tr("Playhead: Timeline frame %1 (marked in both waveforms).").arg(display(frame))
                               : tr("Playhead: Timeline frame %1 (outside the soundtrack).").arg(display(frame));
    reference += tr(" Silent waveform preview: Timeline frames %1 to %2.").arg(display(first), display(first + count - 1));
    auto* const guide = plain(reference, &dialog);
    guide->setObjectName(QStringLiteral("BoardSoundSlipReference"));
    layout->addWidget(guide);

    auto* const before = plain(tr("Before: %1").arg(range(clip.sourceOffset)), &dialog);
    before->setObjectName(QStringLiteral("BoardSoundSlipBefore"));
    layout->addWidget(before);
    auto* const oldWave = new SlipWaveform(&dialog);
    oldWave->setObjectName(QStringLiteral("BoardSoundSlipCurrentWave"));
    oldWave->setAccessibleName(tr("Current source waveform"));
    oldWave->setAccessibleDescription(reference + QLatin1Char(' ') + range(clip.sourceOffset));
    oldWave->showPeaks(source.peaks(clip.sourceOffset + (first - clip.start), count, rate), marker);
    layout->addWidget(oldWave);

    auto* const editRow = new QHBoxLayout;
    auto* const label = plain(tr("Slip by (source frames):"), &dialog);
    auto* const offset = new SlipSpinBox(&dialog);
    offset->setObjectName(QStringLiteral("BoardSoundSlipOffset"));
    offset->setAccessibleName(tr("Slip by source frames"));
    offset->setRange(-clip.sourceOffset, maximum - clip.sourceOffset);
    offset->setValue(0);
    label->setBuddy(offset);
    editRow->addWidget(label);
    editRow->addWidget(offset);
    editRow->addStretch();
    layout->addLayout(editRow);
    QString const directions = tr("Source frames are counted at the storyboard's %1 fps. A positive slip uses later source audio, so a cue occurs earlier against picture. A negative slip makes it occur later.")
        .arg(locale.toString(rate, 'g', 8));
    offset->setAccessibleDescription(directions);
    offset->setToolTip(directions);
    layout->addWidget(plain(directions, &dialog));

    auto* const after = plain({}, &dialog);
    after->setObjectName(QStringLiteral("BoardSoundSlipAfter"));
    layout->addWidget(after);
    auto* const newWave = new SlipWaveform(&dialog);
    newWave->setObjectName(QStringLiteral("BoardSoundSlipProposedWave"));
    newWave->setAccessibleName(tr("Proposed source waveform"));
    layout->addWidget(newWave);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Slip"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("BoardSoundSlipApply"));
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    QString const staleMessage = tr("The storyboard or reference frame changed. Close this dialog and open Slip Soundtrack again.");
    bool stale = false;
    auto const refresh = [&] {
        bool const valid = !stale && offset->hasAcceptableInput();
        int const delta = offset->value();
        if (valid) {
            int const proposed = clip.sourceOffset + delta;
            after->setText(tr("After: %1").arg(range(proposed)));
            newWave->setAccessibleDescription(reference + QLatin1Char(' ') + range(proposed));
            newWave->showPeaks(source.peaks(proposed + (first - clip.start), count, rate), marker);
        } else {
            after->setText(stale ? staleMessage : tr("Enter a whole number within the available source range."));
            newWave->setAccessibleDescription(after->text());
            newWave->showPeaks({}, -1);
        }
        apply->setEnabled(valid && delta != 0);
    };
    auto const invalidate = [&] {
        stale = true;
        refresh();
    };
    connect(offset, &QSpinBox::valueChanged, &dialog, refresh);
    connect(offset->lineEdit(), &QLineEdit::textChanged, &dialog, refresh);
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int current) {
        if (current != frame)
            invalidate();
    });
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, [&](bool playing) {
        if (playing)
            invalidate();
    });

    refresh();
    dialog.resize(QSize(540, 350).boundedTo(owner->screen()->availableGeometry().size() - QSize(24, 32)));
    offset->setFocus();
    offset->selectAll();
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || path != m_document.path() || pack != m_document.packPath() || frame != m_timeline->frame()
        || address != m_selected || clip != m_document.project().sound || rate != m_document.project().fps) {
        notice(staleMessage);
        return;
    }
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }
    if (!offset->hasAcceptableInput() || offset->value() == 0)
        return;

    auto* const rail = m_timeline->horizontalScrollBar();
    int const pan = rail->value();
    QScopedValueRollback const follow(m_followedPanelOffset, std::optional<int>{localFrame});
    if (m_document.slipSound(clip, source.signature(), clip.sourceOffset + offset->value())) {
        rail->setValue(pan);
        notice(tr("Soundtrack slipped. Its Timeline position and duration stayed the same."));
    } else {
        notice(tr("The soundtrack source changed or is no longer available. No edit was made."));
    }
}
