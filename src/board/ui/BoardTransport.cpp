#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/Theme.h"

#include <QAction>
#include <QDockWidget>
#include <QInputDialog>
#include <QKeySequence>
#include <QStatusBar>
#include <limits>

namespace {
void setTransportEnabled(ActionManager& actions, char const* id, bool enabled)
{
    if (auto* action = actions.action(QLatin1String(id)))
        action->setEnabled(enabled);
}

void updateTransportSteps(ActionManager& actions, BoardTimeline const& timeline, bool playing)
{
    int const frame = timeline.frame();
    int const length = timeline.length();
    auto const* span = timeline.spanAt(frame);
    // A frame step at a playback boundary can still stop playback.
    setTransportEnabled(actions, "BoardPreviousFrame", span && (playing || frame > 0));
    setTransportEnabled(actions, "BoardNextFrame", span && (playing || frame < length - 1));
    setTransportEnabled(actions, "BoardPanelPrevious", span && span->start > 0);
    setTransportEnabled(actions, "BoardPanelNext", span && span->start + span->length < length);
}
}

void BoardWindow::buildTimeline()
{
    m_timelineDock = new QDockWidget(tr("Timeline"), this);
    m_timelineDock->setObjectName(QStringLiteral("BoardTimelineDock"));
    m_timelineDock->setAllowedAreas(Qt::TopDockWidgetArea | Qt::BottomDockWidgetArea);
    m_timeline = new BoardTimeline(m_timelineDock);
    m_timelineDock->setWidget(m_timeline);
    addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
    tabifyDockWidget(m_thumbnailDock, m_timelineDock);
    m_thumbnailDock->raise();
    m_playback = new BoardPlayback(&m_document, this);
    m_timeline->addSoundtrackSlipControl();
    m_timeline->addPanelReviewControl();
    connect(m_timeline, &BoardTimeline::panelReviewRequested, this, &BoardWindow::showPanelReview);
    connect(m_timeline, &BoardTimeline::illustratedReviewMenuRequested, this, &BoardWindow::showIllustratedReviewMenu);
    connect(m_timeline, &BoardTimeline::soundtrackSlipRequested, this, &BoardWindow::showSoundtrackSlip);
    connect(m_timeline, &BoardTimeline::soundtrackWavMenuRequested, this, &BoardWindow::showSoundtrackWavMenu);
    connect(m_timeline, &BoardTimeline::seek, m_playback, [this](int frame) { m_playback->seek(frame); });
    connect(m_timeline, &BoardTimeline::durationChanged, this, [this](int shot, int panel, int frames) {
        // A duration edit reloads Stage artwork and would detach a live text draft.
        if (m_stage->canvas()->textEntryActive()) {
            if (m_document.canSetPanelLength(shot, panel, frames))
                statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before resizing a panel."), 4000);
            return;
        }
        m_document.setPanelLength(shot, panel, frames);
    });
    connect(m_playback, &BoardPlayback::frameChanged, this, &BoardWindow::showPlaybackFrame);
    connect(m_playback, &BoardPlayback::playingChanged, this, [this](bool playing) {
        if (!playing) {
            if (m_cameraPreview)
                showPlaybackFrame(m_timeline->frame());
            else
                m_stage->hidePreview();
        }
        updatePlaybackActions();
    });
    connect(m_playback, &BoardPlayback::message, this, [this](QString const& text) { statusBar()->showMessage(text, 4500); });
}

void BoardWindow::showPlaybackFrame(int frame)
{
    // A stopped playback seek is an explicit navigation. Do not settle a
    // draft from a playback tick or from the generic project refresh.
    if (!m_playback->playing())
        if (auto const* target = m_timeline->spanAt(frame);
            target && !preparePanelNavigation(target->shot, target->panel)) {
            m_playback->seek(m_timeline->frame(), false);
            return;
        }
    m_timeline->setFrame(frame, true);
    updateTransportSteps(*m_actions, *m_timeline, m_playback->playing());
    auto const* span = m_timeline->spanAt(frame);
    if (!span)
        return;
    auto const address = qMakePair(span->shot, span->panel);
    if (address != m_selected)
        selectPanel(span->shot, span->panel, false, false);
    auto const& shots = m_document.project().shots;
    int const dissolve = span->shot > 0 && span->panel == 0 ? std::min(span->length, shots[span->shot].dissolve) : 0;
    int const offset = frame - span->start;
    m_stage->setCameraFrame(offset, frame);
    bool const playing = m_playback->playing();
    bool const throughCamera = m_cameraPreview || playing;
    using Reason = BoardStage::PreviewReason;
    Reason const reason = playing
        ? (m_cameraPreview ? Reason::PlaybackWithCamera : Reason::Playback)
        : (m_cameraPreview ? Reason::Camera : Reason::Dissolve);
    if (offset < dissolve && (throughCamera || !m_stage->cameraTool())) {
        auto const previous = qMakePair(span->shot - 1, int(shots[span->shot - 1].panels.size()) - 1);
        m_stage->showPreview(address, offset, frame, previous, double(offset + 1) / dissolve, reason);
    } else if (throughCamera) {
        m_stage->showPreview(address, offset, frame, {-1, -1}, 1.0, reason);
    } else {
        m_stage->hidePreview();
    }
    updateCameraActions();
}


void BoardWindow::updatePlaybackActions()
{
    bool const active = m_timeline->length() > 0;
    bool const playing = m_playback->playing();
    bool const hasSound = !m_document.project().sound.asset.isEmpty();
    auto enabled = [this](char const* id, bool on) { setTransportEnabled(*m_actions, id, on); };
    enabled("BoardPlay", active);
    enabled("BoardStop", playing);
    enabled("BoardMovePanelEarlier", canMoveCurrentPanel(-1));
    enabled("BoardMovePanelLater", canMoveCurrentPanel(1));
    enabled("BoardFirstFrame", active);
    enabled("BoardLastFrame", active);
    updateTransportSteps(*m_actions, *m_timeline, playing);
    for (auto id : {"BoardPanelFirst", "BoardPanelLast",
                    "BoardScenePrevious", "BoardSceneNext", "BoardSequencePrevious", "BoardSequenceNext",
                    "BoardGoToScene", "BoardGoToFrame"})
        enabled(id, active);
    enabled("BoardSoundImport", active);
    enabled("BoardSoundRelink", active && hasSound);
    enabled("BoardSoundPosition", active && hasSound);
    enabled("BoardSoundMute", active && hasSound);
    enabled("BoardSoundRemove", active && hasSound);
    if (auto* soundImport = m_actions->action(QStringLiteral("BoardSoundImport")))
        soundImport->setText(hasSound ? tr("Replace Sound...") : tr("Import Sound..."));
    if (auto* action = m_actions->action(QStringLiteral("BoardPlay"))) {
        QString const label = playing ? tr("Pause") : tr("Play");
        if (action->text() != label) {
            QString const shortcut = action->shortcut().toString(QKeySequence::NativeText);
            action->setText(label);
            action->setToolTip(shortcut.isEmpty() ? label : tr("%1  (%2)").arg(label, shortcut));
            action->setIcon(Theme::icon(ActionManager::defaultDirectory(),
                playing ? QStringLiteral("board/pause") : QStringLiteral("board/play")));
        }
    }
    m_actions->setChecked(QStringLiteral("BoardPlay"), playing);
    m_actions->setChecked(QStringLiteral("BoardSoundMute"), m_document.project().sound.muted);
}

void BoardWindow::useTransport(QString const& operation)
{
    if (operation == QLatin1String("play"))
        m_playback->toggle();
    else if (operation == QLatin1String("stop"))
        m_playback->stop();
    else if (operation == QLatin1String("first"))
        m_playback->seek(0);
    else if (operation == QLatin1String("last"))
        m_playback->seek(m_timeline->length() - 1);
    else if (operation == QLatin1String("previous") || operation == QLatin1String("next"))
        m_playback->seek(m_timeline->frame() + (operation == QLatin1String("previous") ? -1 : 1));
    else
        navigateBoard(operation);
}

void BoardWindow::loopPlayback(bool enabled) { m_playback->setLoop(enabled); }

void BoardWindow::editTiming(QString const& operation)
{
    auto const [shot, panel] = m_selected;
    auto const* current = m_document.panel(shot, panel);
    if (!current)
        return;
    m_playback->stop();
    bool accepted = false;
    if (operation == QLatin1String("duration")) {
        int const frames = QInputDialog::getInt(this, tr("Panel Duration"), tr("Frames"), current->length, 1, 1000000, 1, &accepted);
        if (!accepted)
            return;
        if (m_stage->canvas()->textEntryActive()) {
            // A project refresh would replace the scratch scene that owns the open Stage text.
            if (m_document.canSetPanelLength(shot, panel, frames))
                statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before changing the panel duration."), 4000);
            return;
        }
        m_document.setPanelLength(shot, panel, frames);
    } else if (operation == QLatin1String("zoom-in") || operation == QLatin1String("zoom-out")) {
        m_timeline->zoom(operation == QLatin1String("zoom-in") ? 1 : -1);
    } else if (shot > 0) {
        auto const& scene = m_document.project().shots[shot];
        int const maximum = scene.panels.first().length;
        int const frames = QInputDialog::getInt(this, tr("Scene Dissolve"), tr("Frames into this scene (0 for a cut)"),
            std::min(scene.dissolve, maximum), 0, maximum, 1, &accepted);
        if (accepted)
            m_document.setDissolve(shot, frames);
    }
}

void BoardWindow::navigateBoard(QString const& operation)
{
    auto const* span = m_timeline->spanAt(m_timeline->frame());
    if (!span)
        return;
    int const start = span->start;
    int const end = start + span->length;
    int const shot = span->shot;
    auto const& project = m_document.project();
    auto const& scenes = project.shots;
    int frame = -1;
    if (operation == QLatin1String("panel-first")) {
        frame = start;
    } else if (operation == QLatin1String("panel-last")) {
        frame = end - 1;
    } else if (operation == QLatin1String("panel-previous")) {
        if (auto const* previous = m_timeline->spanAt(start - 1))
            frame = previous->start;
    } else if (operation == QLatin1String("panel-next")) {
        if (end < m_timeline->length())
            frame = end;
    } else if (operation == QLatin1String("scene-previous")) {
        frame = m_timeline->panelStart(shot - 1, 0);
    } else if (operation == QLatin1String("scene-next")) {
        frame = m_timeline->panelStart(shot + 1, 0);
    } else if (operation == QLatin1String("sequence-previous")) {
        auto const group = BoardProject::SceneGroup::Sequence;
        int const previous = project.groupRange(shot, group).first - 1;
        if (previous >= 0)
            frame = m_timeline->panelStart(project.groupRange(previous, group).first, 0);
    } else if (operation == QLatin1String("sequence-next")) {
        frame = m_timeline->panelStart(project.groupRange(shot, BoardProject::SceneGroup::Sequence).second, 0);
    } else if (operation == QLatin1String("go-to-frame")) {
        m_playback->stop();
        bool accepted = false;
        int const offset = project.startFrame;
        int const length = m_timeline->length();
        qint64 const first = BoardFrameNumbers::display(offset, 0);
        qint64 const last = BoardFrameNumbers::display(offset, length - 1);
        qint64 const current = BoardFrameNumbers::display(offset, m_timeline->frame());
        QString const label = tr("Project frame (%1 to %2):").arg(first).arg(last);
        // A zero-decimal double spin box represents even the largest project frame number exactly.
        qint64 const number = last <= std::numeric_limits<int>::max()
            ? QInputDialog::getInt(this, tr("Go to Frame"), label, int(current), int(first), int(last), 1, &accepted)
            : qint64(QInputDialog::getDouble(this, tr("Go to Frame"), label,
                double(current), double(first), double(last), 0, &accepted));
        if (accepted)
            frame = BoardFrameNumbers::index(offset, length, number);
    } else if (operation == QLatin1String("go-to-scene")) {
        m_playback->stop();
        QStringList choices;
        for (qsizetype i = 0; i < scenes.size(); ++i)
            choices.append(tr("%1 — %2").arg(i + 1).arg(scenes[i].name));
        bool accepted = false;
        QString const choice = QInputDialog::getItem(this, tr("Go to Scene"), tr("Scene:"), choices, shot, false, &accepted);
        if (accepted)
            frame = m_timeline->panelStart(int(choices.indexOf(choice)), 0);
    }
    if (frame >= 0)
        m_playback->seek(frame);
}
