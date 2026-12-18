#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"
#include "actions/manager/ActionManager.h"

#include <QInputDialog>
#include <QMenu>
#include <QStatusBar>
#include <QUndoCommand>
#include <functional>
#include <utility>

namespace {

// Adjacent moves swap the same two addresses in either direction. Keep UI
// selection with the real artwork without matching names or storing IDs.
class FollowPanelSwap final : public QUndoCommand {
public:
    explicit FollowPanelSwap(std::function<void()> follow) : m_follow(std::move(follow)) {}
    void redo() override { m_follow(); }
    void undo() override { m_follow(); }

private:
    std::function<void()> m_follow;
};

}  // namespace

bool BoardWindow::canMoveCurrentPanel(int direction) const
{
    auto const [shot, panel] = m_selected;
    return !m_document.path().isEmpty() && !m_playback->playing()
        && m_document.panel(shot, panel) && m_document.panel(shot, panel + direction);
}

void BoardWindow::dismissPanelMoveMenus()
{
    // A shown menu belongs to the panel it opened on, not a new selection or project.
    if (auto* move = m_actions->action(QStringLiteral("BoardMovePanelEarlier")))
        for (auto* object : move->associatedObjects())
            if (auto* menu = qobject_cast<QMenu*>(object); menu && menu->isVisible())
                menu->hide();
}

void BoardWindow::moveCurrentPanel(int direction)
{
    if (!canMoveCurrentPanel(direction))
        return;
    auto* const canvas = m_stage->canvas();
    auto const* text = canvas->findChild<QWidget*>(QStringLiteral("TextEntry"));
    if (m_captions->hasUncommittedPanelEdit() || canvas->planeInputActive() || (text && text->isVisible())) {
        statusBar()->showMessage(tr("Finish the current edit before moving the panel."), 3000);
        return;
    }

    auto const [shot, panel] = m_selected;
    int const neighbour = panel + direction;
    auto* const history = m_document.undoStack();
    history->beginMacro(BoardDocument::tr("Reorder Panels"));
    auto const moved = m_document.movePanel(shot, panel, shot, neighbour, direction > 0);
    if (moved.first >= 0)
        history->push(new FollowPanelSwap([this, shot, panel, neighbour] {
            if (m_selected.first != shot || (m_selected.second != panel && m_selected.second != neighbour))
                return;
            int const start = m_timeline->panelStart(shot, m_selected.second);
            m_panelReorderOffset = start < 0 ? 0 : m_timeline->frame() - start;
            m_selected.second = m_selected.second == panel ? neighbour : panel;
        }));
    history->endMacro();
}

void BoardWindow::editArrangement(QString const& operation)
{
    if (operation == QLatin1String("move-panel-earlier") || operation == QLatin1String("move-panel-later")) {
        moveCurrentPanel(operation == QLatin1String("move-panel-earlier") ? -1 : 1);
        return;
    }
    m_playback->stop();
    auto const [shot, panel] = m_selected;
    auto const& project = m_document.project();
    if (shot < 0 || shot >= project.shots.size() || panel < 0 || panel >= project.shots[shot].panels.size())
        return;
    int const frames = defaultPanelFrames(project.fps);
    if (operation == QLatin1String("new-scene")) {
        if (m_document.addShot(QString::number(project.shots.size() + 1), frames, shot))
            selectPanel(shot + 1, 0);
    } else if (operation == QLatin1String("duplicate-scene")) {
        if (m_document.duplicateShot(shot))
            selectPanel(shot + 1, panel);
    } else if (operation == QLatin1String("remove-scene")) {
        if (m_document.removeShot(shot))
            selectPanel(std::min(shot, int(m_document.project().shots.size()) - 1), 0);
    } else if (operation == QLatin1String("split-scene")) {
        if (m_document.splitShot(shot, panel))
            selectPanel(shot + 1, 0);
    } else if (operation == QLatin1String("new-panel")) {
        if (m_document.addPanel(shot, frames, panel))
            selectPanel(shot, panel + 1);
    } else if (operation == QLatin1String("duplicate-panel")) {
        if (m_document.duplicatePanel(shot, panel))
            selectPanel(shot, panel + 1);
    } else if (operation == QLatin1String("remove-panel")) {
        m_document.removePanel(shot, panel);
    } else if (operation == QLatin1String("split-panel")) {
        int const length = project.shots[shot].panels[panel].length;
        if (length < 2)
            return;
        int first = m_timeline->frame() - m_timeline->panelStart(shot, panel);
        bool accepted = first > 0 && first < length;
        if (!accepted)
            first = QInputDialog::getInt(this, tr("Split Panel"), tr("Frames in the first panel:"),
                                        length / 2, 1, length - 1, 1, &accepted);
        if (accepted && m_document.splitPanel(shot, panel, first))
            selectPanel(shot, panel + 1);
    }
}

void BoardWindow::dropPanel(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after, bool wholeScene)
{
    if (wholeScene) {
        int const shot = m_document.moveShot(sourceShot, targetShot, after);
        if (shot >= 0)
            selectPanel(shot, sourcePanel);
    } else {
        auto const moved = m_document.movePanel(sourceShot, sourcePanel, targetShot, targetPanel, after);
        if (moved.first >= 0)
            selectPanel(moved.first, moved.second);
    }
}
