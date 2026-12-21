// Eclipse - two read-only Storyboard frame snapshots for editorial comparison.
#include "board/ui/BoardWindow.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QScreen>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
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

QString const slotA = QStringLiteral("A");
QString const slotB = QStringLiteral("B");

class SnapshotImage final : public QLabel {
public:
    explicit SnapshotImage(QWidget* parent) : QLabel(parent)
    {
        setAlignment(Qt::AlignCenter);
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setFrameShape(QFrame::StyledPanel);
    }

    QSize sizeHint() const override { return {230, 130}; }
    QSize minimumSizeHint() const override { return {100, 66}; }

    void showImage(QImage const& image)
    {
        m_image = image;
        refit();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        refit();
    }

private:
    void refit()
    {
        if (m_image.isNull()) {
            setText(BoardWindow::tr("No capture"));
            return;
        }
        QSize const room = (contentsRect().size() - QSize(6, 6)).expandedTo(QSize(1, 1));
        setPixmap(QPixmap::fromImage(m_image.scaled(room, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    }

    QImage m_image;
};

QLabel* detail(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString names(BoardProject const& project, BoardSpan const& span)
{
    auto const& shot = project.shots[span.shot];
    auto const& panel = shot.panels[span.panel];
    return BoardWindow::tr("Scene %1: %2 / Panel %3: %4")
        .arg(QString::number(span.shot + 1), shot.name, QString::number(span.panel + 1),
             panel.name.isEmpty() ? BoardWindow::tr("Unnamed panel") : panel.name);
}

QString timing(BoardProject const& project, BoardSpan const& span, int frame)
{
    QLocale const locale;
    return BoardWindow::tr("Project frame %1. Panel frame %2 of %3 at %4 fps.")
        .arg(locale.toString(BoardFrameNumbers::display(project.startFrame, frame)),
             locale.toString(frame - span.start + 1), locale.toString(span.length),
             locale.toString(project.fps, 'g', QLocale::FloatingPointShortest));
}

void setLiteral(ElidedLabel& label, QString const& text)
{
    label.setFullText(text, QStringLiteral("<span>%1</span>").arg(text.toHtmlEscaped()));
}

}  // namespace

void BoardWindow::buildPanelComparisonControls()
{
    for (auto* const dock : {m_timelineDock, m_thumbnailDock}) {
        auto* const title = qobject_cast<BoardDockTitle*>(dock->titleBarWidget());
        if (!title)
            continue;
        auto* const button = new QToolButton(title);
        button->setObjectName(QStringLiteral("BoardPanelComparisonButton"));
        button->setText(tr("A/B"));
        button->setAccessibleName(tr("Compare Panel Snapshots"));
        button->setToolTip(tr("Compare two temporary Storyboard stills without editing the board"));
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::TabFocus);
        button->setStyleSheet(QStringLiteral("QToolButton { padding: 0px 5px; }"));
        title->addLeadingControl(*button);
        auto const enable = [this, button] { button->setEnabled(!m_document.path().isEmpty()); };
        connect(&m_document, &BoardDocument::projectChanged, button, enable);
        connect(button, &QToolButton::clicked, this, [this, button] { showPanelComparison(*button); });
        enable();
    }
    connect(&m_document, &BoardDocument::projectAboutToReset, this, [this] { m_panelSnapshots = {}; });
}

void BoardWindow::showPanelComparison(QWidget& source)
{
    auto const draftNotice = [this]() -> QString {
        if (m_stage->canvas()->textEntryActive())
            return tr("Use Go to Stage to finish or cancel the text before comparing panel snapshots.");
        if (m_captions->hasUncommittedPanelEdit())
            return tr("Finish or cancel the pending panel name or duration in the Inspector.");
        if (m_stage->canvas()->planeInputActive())
            return tr("Finish or cancel the drawing gesture before comparing panel snapshots.");
        return {};
    };
    if (m_comparingPanels || m_document.path().isEmpty())
        return;
    if (QString const blocked = draftNotice(); !blocked.isEmpty()) {
        statusBar()->showMessage(blocked, 5500);
        QToolTip::showText(source.mapToGlobal(QPoint(0, source.height())), blocked, &source);
        return;
    }
    QScopedValueRollback const opening(m_comparingPanels, true);

    QString const path = m_document.path(), pack = m_document.packPath();
    int const frame = m_timeline->frame();
    auto const address = m_selected;
    auto const* spanAtOpening = m_timeline->spanAt(frame);
    bool const hasFrame = spanAtOpening && address == qMakePair(spanAtOpening->shot, spanAtOpening->panel);
    BoardSpan const span = hasFrame ? *spanAtOpening : BoardSpan{};
    bool const openedPlaying = m_playback->playing();
    bool stale = false;
    auto const stillCurrent = [&] {
        return hasFrame && !stale && !openedPlaying && !m_playback->playing()
            && path == m_document.path() && pack == m_document.packPath()
            && frame == m_timeline->frame() && address == m_selected;
    };

    QDialog dialog(source.window());
    dialog.setWindowTitle(tr("Panel Snapshots"));
    dialog.setObjectName(QStringLiteral("BoardPanelComparisonDialog"));
    auto* const layout = new QVBoxLayout(&dialog);
    layout->addWidget(detail(tr("Keep two temporary stills while this board is open. Close to edit or choose another frame, then reopen A/B. Captures show the authored camera and any dissolve, without audio."), &dialog));

    auto* const current = new ElidedLabel(&dialog);
    current->setObjectName(QStringLiteral("BoardComparisonCurrent"));
    current->setTextFormat(Qt::PlainText);
    current->setWidthMode(ElidedLabel::WidthMode::Readout);
    layout->addWidget(current);
    auto* const state = detail({}, &dialog);
    state->setObjectName(QStringLiteral("BoardComparisonState"));
    layout->addWidget(state);

    auto* const commands = new QHBoxLayout;
    auto* const mode = new QComboBox(&dialog);
    mode->setObjectName(QStringLiteral("BoardComparisonMode"));
    mode->setAccessibleName(tr("Snapshot comparison view"));
    mode->addItems({tr("Side by side"), tr("Show A"), tr("Show B")});
    commands->addWidget(mode);
    commands->addStretch(1);
    std::array buttons{new QPushButton(&dialog), new QPushButton(&dialog)};
    for (int i = 0; i < 2; ++i) {
        buttons[i]->setObjectName(QStringLiteral("BoardComparisonCapture") + (i == 0 ? slotA : slotB));
        buttons[i]->setAutoDefault(false);
        commands->addWidget(buttons[i]);
    }
    layout->addLayout(commands);

    struct Card { QGroupBox* frame; ElidedLabel* who; QLabel* timing; QLabel* note; SnapshotImage* image; };
    auto* const columns = new QHBoxLayout;
    auto const makeCard = [&](QString const& name) -> Card {
        auto* const box = new QGroupBox(tr("Snapshot %1").arg(name), &dialog);
        box->setObjectName(QStringLiteral("BoardComparisonCard") + name);
        auto* const block = new QVBoxLayout(box);
        auto* const image = new SnapshotImage(box);
        image->setObjectName(QStringLiteral("BoardComparisonImage") + name);
        image->setAccessibleName(tr("Snapshot %1 image").arg(name));
        block->addWidget(image, 1);
        auto* const who = new ElidedLabel(box);
        who->setObjectName(QStringLiteral("BoardComparisonIdentity") + name);
        who->setTextFormat(Qt::PlainText);
        who->setWidthMode(ElidedLabel::WidthMode::Readout);
        block->addWidget(who);
        auto* const times = detail({}, box);
        times->setObjectName(QStringLiteral("BoardComparisonTiming") + name);
        block->addWidget(times);
        auto* const note = detail({}, box);
        note->setObjectName(QStringLiteral("BoardComparisonSavedState") + name);
        block->addWidget(note);
        columns->addWidget(box, 1);
        return {box, who, times, note, image};
    };
    std::array cards{makeCard(slotA), makeCard(slotB)};
    layout->addLayout(columns, 1);

    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const clear = footer->addButton(tr("Clear Both"), QDialogButtonBox::ResetRole);
    clear->setObjectName(QStringLiteral("BoardComparisonClear"));
    clear->setAutoDefault(false);
    footer->button(QDialogButtonBox::Close)->setDefault(true);
    layout->addWidget(footer);
    connect(footer, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto const refresh = [&] {
        auto const& project = m_document.project();
        bool const live = stillCurrent();
        QString const draft = live ? draftNotice() : QString{};
        setLiteral(*current, live ? names(project, span) : QString());
        current->setVisible(live);
        state->setText(live && draft.isEmpty() ? timing(project, span, frame)
            : !draft.isEmpty() ? draft
            : openedPlaying ? tr("Playback can continue. Close and pause the board before capturing a new still.")
            : stale ? tr("The board or frame changed. Close and reopen A/B before capturing.")
            : tr("Choose a panel and frame before capturing."));
        bool exists = false;
        for (int i = 0; i < 2; ++i) {
            auto const& snapshot = m_panelSnapshots[i];
            auto const& card = cards[i];
            QString const id = i == 0 ? slotA : slotB;
            bool const has = !snapshot.image.isNull();
            exists = exists || has;
            buttons[i]->setText(has ? tr("Replace %1").arg(id) : tr("Capture %1").arg(id));
            buttons[i]->setEnabled(live && draft.isEmpty());
            buttons[i]->setToolTip(has ? tr("Replace snapshot %1 with this frame.").arg(id)
                                      : tr("Capture this frame as snapshot %1.").arg(id));
            card.image->showImage(snapshot.image);
            card.image->setAccessibleDescription(has ? tr("%1 %2 %3").arg(snapshot.identity, snapshot.timing, snapshot.note)
                                                     : tr("No snapshot captured."));
            setLiteral(*card.who, snapshot.identity);
            card.who->setVisible(has);
            card.timing->setText(snapshot.timing);
            card.timing->setVisible(has);
            card.note->setText(snapshot.note);
            card.note->setVisible(has);
            card.frame->setVisible(mode->currentIndex() == 0 || mode->currentIndex() == i + 1);
        }
        clear->setEnabled(exists);
    };
    auto const invalidate = [&] {
        if (!stale) {
            stale = true;
            refresh();
        }
    };
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, [&] {
        stale = true;
        refresh();
    });
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int now) {
        if (!openedPlaying && now != frame)
            invalidate();
    });
    connect(mode, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(clear, &QPushButton::clicked, &dialog, [&] {
        m_panelSnapshots = {};
        refresh();
    });
    for (int i = 0; i < 2; ++i) {
        connect(buttons[i], &QPushButton::clicked, &dialog, [&, i] {
            if (!stillCurrent() || !draftNotice().isEmpty()) {
                refresh();
                return;
            }
            auto const& project = m_document.project();
            QSize size(project.width, project.height);
            if (size.width() > 480 || size.height() > 270)
                size.scale(QSize(480, 270), Qt::KeepAspectRatio);
            BoardRender render(project);
            QImage picture = render.frame(frame, size.expandedTo(QSize(1, 1)), QColor(238, 238, 238), false);
            if (picture.isNull()) {
                state->setText(tr("The frame could not be captured. Existing snapshots were kept."));
                return;
            }
            bool const blended = span.shot > 0 && span.panel == 0
                && frame - span.start + 1 < std::min(span.length, project.shots[span.shot].dissolve);
            QString const saved = !m_document.undoStack()->isClean() ? tr("From a board with unsaved changes.")
                : m_document.isPackCommitted() ? tr("From the saved board.") : tr("From saved changes not yet packed.");
            m_panelSnapshots[i] = {std::move(picture), names(project, span), timing(project, span, frame),
                                   blended ? tr("%1 Includes an incoming dissolve.").arg(saved) : saved};
            refresh();
        });
    }

    refresh();
    QSize const area = source.screen()->availableGeometry().size() - QSize(20, 32);
    dialog.resize(QSize(560, 398).boundedTo(area.expandedTo(dialog.minimumSizeHint())));
    footer->button(QDialogButtonBox::Close)->setFocus();
    dialog.exec();
}
