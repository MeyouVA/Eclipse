#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardTimeline.h"
#include "actions/manager/ActionManager.h"

#include <QApplication>
#include <QInputDialog>
#include <QMenu>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QTimer>
#include <QUndoCommand>
#include <functional>
#include <utility>

namespace {

constexpr auto thumbnailContext = "BoardThumbnailContextMenu";
constexpr auto outlineContext = "BoardOutlineContextMenu";

// Keep UI selection with the actual artwork as panel addresses are reordered.
class FollowPanelReorder final : public QUndoCommand {
public:
    explicit FollowPanelReorder(std::function<void(bool)> follow) : m_follow(std::move(follow)) {}
    void redo() override { m_follow(true); }
    void undo() override { m_follow(false); }

private:
    std::function<void(bool)> m_follow;
};

}  // namespace

bool BoardWindow::canMoveCurrentPanel(int direction) const
{
    auto const [shot, panel] = m_selected;
    return !m_document.path().isEmpty() && !m_playback->playing()
        && m_document.panel(shot, panel) && m_document.panel(shot, panel + direction);
}

void BoardWindow::dismissPanelMenus()
{
    // A shown menu belongs to the panel it opened on, not a new selection or project.
    for (auto* menu : m_thumbnails->findChildren<QMenu*>(QLatin1String(thumbnailContext), Qt::FindDirectChildrenOnly))
        if (menu->isVisible())
            menu->hide();
    for (auto* menu : m_outline->findChildren<QMenu*>(QLatin1String(outlineContext), Qt::FindDirectChildrenOnly))
        if (menu->isVisible())
            menu->hide();
    if (auto* move = m_actions->action(QStringLiteral("BoardMovePanelEarlier")))
        for (auto* object : move->associatedObjects())
            if (auto* menu = qobject_cast<QMenu*>(object); menu && menu->isVisible())
                menu->hide();
}

bool BoardWindow::panelEditInProgress() const
{
    auto* const canvas = m_stage->canvas();
    auto const* text = canvas->findChild<QWidget*>(QStringLiteral("TextEntry"));
    return m_captions->hasUncommittedPanelEdit() || canvas->planeInputActive() || (text && text->isVisible());
}

void BoardWindow::showPanelContext(int shot, int panel, QPersistentModelIndex const& target, QPoint const& anchor)
{
    auto const selected = m_selected;
    auto const address = qMakePair(shot, panel);
    auto const validTarget = [this, target, selected, address] {
        auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
        // Caption composition can still be live before it has reached the model.
        if (!target.isValid() || target.model() != m_thumbnails->model() || m_thumbnails->panelAddress(target) != address
            || m_selected != selected || !m_document.panel(address.first, address.second)
            || m_document.path().isEmpty() || m_playback->playing() || !m_thumbnails->isVisible()
            || m_thumbnails->visibleRegion().isEmpty() || panelEditInProgress()
            || (caption && m_captions->isAncestorOf(caption)))
            return false;
        // Overview can temporarily hide the editor without ending its draft.
        if (m_stage->canvas()->textEntryActive()) {
            if (address != selected)
                statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before showing another panel."), 4000);
            return false;
        }
        return true;
    };
    if (QApplication::activePopupWidget() || !validTarget())
        return;

    auto* const menu = new QMenu(m_thumbnails);
    menu->setObjectName(QLatin1String(thumbnailContext));
    menu->setAccessibleName(tr("Panel %1 commands").arg(panel + 1));
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    connect(m_playback, &BoardPlayback::playingChanged, menu, [menu](bool playing) {
        if (playing)
            menu->hide();
    });
    menu->addSection(tr("Panel %1").arg(panel + 1));

    auto afterDismissal = [this, validTarget](QAction* action, auto invoke) {
        connect(action, &QAction::triggered, this, [this, validTarget, invoke] {
            // Let the native popup unwind before rebuilding the cards or
            // opening an editor. The target may have changed in the meantime.
            QTimer::singleShot(0, this, [validTarget, invoke] {
                if (validTarget())
                    invoke();
            });
        });
    };
    if (selected == address && target == m_thumbnails->currentIndex()) {
        // Keep the normal actions and shortcuts in their original menus. The
        // card's commands are valid only while this exact card remains current.
        auto add = [this, menu, afterDismissal, target](char const* id) {
            if (auto* const action = m_actions->action(QLatin1String(id))) {
                auto* const item = menu->addAction(action->icon(), action->text());
                item->setObjectName(action->objectName());
                item->setEnabled(action->isEnabled());
                connect(action, &QAction::changed, item, [action, item] { item->setEnabled(action->isEnabled()); });
                afterDismissal(item, [this, action, target] {
                    if (target == m_thumbnails->currentIndex() && action->isEnabled())
                        action->trigger();
                });
            }
        };
        add("BoardRenamePanel");
        add("BoardPanelDuration");
        menu->addSeparator();
        add("BoardMovePanelEarlier");
        add("BoardMovePanelLater");
    } else {
        // Reveal deliberately, rather than applying current-panel edits to
        // the panel that happened to be open when another card was clicked.
        auto* const show = menu->addAction(tr("Show in Stage"));
        show->setObjectName(QStringLiteral("BoardThumbnailShowPanel"));
        afterDismissal(show, [this, target, address] {
            selectPanel(address.first, address.second);
            if (m_stage->isHidden() && m_selected == address && target == m_thumbnails->currentIndex())
                revealView(QStringLiteral("stage"), false);
        });
    }
    menu->popup(anchor);
}

void BoardWindow::showOutlineContext(QModelIndex const& index, QPoint const& anchor)
{
    auto* const reveal = m_actions->action(QStringLiteral("BoardCaptionsShow"));
    auto const address = m_thumbnails->panelAddress(index);
    auto const selected = m_selected;
    QPersistentModelIndex const target(index);
    auto validTarget = [this, reveal, target, address, selected] {
        if (!reveal || !reveal->isEnabled() || !target.isValid() || target.model() != m_outline->model()
            || m_thumbnails->panelAddress(target) != address || m_selected != selected
            || !m_document.panel(address.first, address.second) || m_document.path().isEmpty()
            || !m_outline->isVisible() || m_outline->visibleRegion().isEmpty()
            || m_playback->playing() || panelEditInProgress())
            return false;
        // Overview can hide a live Stage editor. Same-panel details leave that draft alone.
        if (address != selected && m_stage->canvas()->textEntryActive()) {
            statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before showing another panel."), 4000);
            return false;
        }
        return true;
    };
    if (QApplication::activePopupWidget() || !validTarget())
        return;

    auto* const menu = new QMenu(m_outline);
    menu->setObjectName(QLatin1String(outlineContext));
    menu->setAccessibleName(tr("Panel %1 commands").arg(address.second + 1));
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    connect(m_playback, &BoardPlayback::playingChanged, menu, [menu](bool playing) {
        if (playing)
            menu->hide();
    });
    auto* const details = menu->addAction(tr("Show Panel Details"));
    details->setObjectName(QStringLiteral("BoardOutlinePanelDetails"));
    connect(details, &QAction::triggered, this, [this, address, reveal, validTarget] {
        QTimer::singleShot(0, this, [this, address, reveal, validTarget] {
            if (!validTarget())
                return;
            if (m_selected != address)
                selectPanel(address.first, address.second);
            reveal->trigger();
        });
    });
    menu->popup(anchor);
}

void BoardWindow::moveCurrentPanel(int direction)
{
    if (!canMoveCurrentPanel(direction))
        return;
    if (panelEditInProgress()) {
        statusBar()->showMessage(tr("Finish the current edit before moving the panel."), 3000);
        return;
    }

    auto const [shot, panel] = m_selected;
    int const neighbour = panel + direction;
    auto* const history = m_document.undoStack();
    history->beginMacro(BoardDocument::tr("Reorder Panels"));
    auto const moved = m_document.movePanel(shot, panel, shot, neighbour, direction > 0);
    if (moved.first >= 0)
        history->push(new FollowPanelReorder([this, shot, panel, neighbour](bool) {
            if (m_selected.first != shot || (m_selected.second != panel && m_selected.second != neighbour))
                return;
            int const start = m_timeline->panelStart(shot, m_selected.second);
            m_followedPanelOffset = start < 0 ? 0 : m_timeline->frame() - start;
            m_selected.second = m_selected.second == panel ? neighbour : panel;
        }));
    history->endMacro();
}

std::optional<QPair<int, int>> BoardWindow::adjacentSceneDestination(int direction) const
{
    auto const [shot, panel] = m_selected;
    auto const& shots = m_document.project().shots;
    int const target = shot + direction;
    if (m_document.path().isEmpty() || m_playback->playing() || !m_document.panel(shot, panel)
        || shots[shot].panels.size() <= 1 || !m_document.panel(target, 0))
        return std::nullopt;
    return qMakePair(target, direction < 0 ? int(shots[target].panels.size()) : 0);
}

bool BoardWindow::panelSceneMoveEditPending() const
{
    auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    return panelEditInProgress() || m_stage->canvas()->textEntryActive()
        || (caption && m_captions->isAncestorOf(caption));
}

void BoardWindow::populateMovePanelSceneMenu(QMenu* menu)
{
    menu->clear();
    menu->setAccessibleDescription(QString{});
    menu->setToolTipsVisible(true);
    auto const source = m_selected;
    QPersistentModelIndex const sourceRow(m_thumbnails->currentIndex());
    bool const editing = panelSceneMoveEditPending();
    bool anyEnabled = false;
    for (int const direction : {-1, 1}) {
        auto const destination = adjacentSceneDestination(direction);
        bool const previous = direction < 0;
        QString title = previous ? tr("Previous Scene") : tr("Next Scene");
        if (destination)
            title = (previous ? tr("Previous Scene %1 (at end)") : tr("Next Scene %1 (at start)")).arg(destination->first + 1);
        auto* const action = menu->addAction(title);
        action->setObjectName(previous ? QStringLiteral("BoardMovePanelToPreviousScene") : QStringLiteral("BoardMovePanelToNextScene"));
        action->setEnabled(destination && sourceRow.isValid() && m_thumbnails->panelAddress(sourceRow) == source && !editing);
        anyEnabled |= action->isEnabled();
        if (!destination)
            continue;
        QString const scene = m_document.project().shots[destination->first].name;
        QString const help = editing ? tr("Finish the current edit before moving the panel.") : tr("Destination: %1").arg(scene);
        action->setToolTip(Qt::mightBeRichText(help) ? QStringLiteral("<qt>%1</qt>").arg(help.toHtmlEscaped()) : help);
        connect(action, &QAction::triggered, this, [this, source, sourceRow, direction, destination] {
            // Let this native popup unwind, and don't move whatever a newer action selected.
            QTimer::singleShot(0, this, [this, source, sourceRow, direction, destination] {
                if (!sourceRow.isValid() || m_selected != source || m_thumbnails->panelAddress(sourceRow) != source
                    || adjacentSceneDestination(direction) != destination || panelSceneMoveEditPending())
                    return;
                movePanelToAdjacentScene(source, *destination);
            });
        });
    }

    if (anyEnabled)
        return;

    auto const blockedReason = [this, source, sourceRow] {
        if (m_document.path().isEmpty())
            return tr("Open a storyboard to move panels.");
        if (m_playback->playing())
            return tr("Stop playback to move the panel.");
        if (!m_document.panel(source.first, source.second))
            return tr("Select a panel to move.");
        if (m_document.project().shots[source.first].panels.size() <= 1)
            return tr("This scene must keep at least one panel.");
        if (!adjacentSceneDestination(-1) && !adjacentSceneDestination(1))
            return tr("No adjacent scene is available.");
        if (!sourceRow.isValid() || m_thumbnails->panelAddress(sourceRow) != source)
            return tr("Select a panel to move.");
        if (!panelSceneMoveEditPending())
            return QString();
        auto const* canvas = m_stage->canvas();
        if (canvas->textEntryActive())
            return canvas->isVisible() ? tr("Finish or cancel the Stage text first.")
                                       : tr("Use Go to Stage to finish or cancel the text.");
        return tr("Finish the current edit before moving the panel.");
    };

    QString const reason = blockedReason();
    if (reason.isEmpty())
        return;
    auto* const notice = new QAction(reason, menu);
    notice->setObjectName(QStringLiteral("BoardMovePanelUnavailableReason"));
    notice->setEnabled(false);
    menu->insertAction(menu->actions().front(), notice);
    menu->setAccessibleDescription(reason);

    if (m_playback->playing()) {
        connect(m_playback, &BoardPlayback::playingChanged, notice, [menu, notice, blockedReason](bool playing) {
            if (playing || !menu->isVisible())
                return;
            // The destinations remain the original menu snapshot until it reopens.
            QString const next = blockedReason();
            QString const help = next.isEmpty() ? tr("Reopen this menu to refresh the choices.") : next;
            notice->setText(help);
            menu->setAccessibleDescription(help);
        });
    }
}

void BoardWindow::movePanelToAdjacentScene(QPair<int, int> source, QPair<int, int> destination)
{
    bool const append = destination.second > 0;
    auto* const history = m_document.undoStack();
    history->beginMacro(BoardDocument::tr("Reorder Panels"));
    auto const moved = m_document.movePanel(source.first, source.second, destination.first,
        append ? destination.second - 1 : 0, append);
    if (moved == destination)
        history->push(new FollowPanelReorder([this, source, destination](bool forward) {
            auto const from = forward ? source : destination;
            auto const to = forward ? destination : source;
            int const start = m_timeline->panelStart(m_selected.first, m_selected.second);
            if (start < 0)
                return;
            m_followedPanelOffset = m_timeline->frame() - start;
            if (m_selected == from)
                m_selected = to;
            else if (m_selected.first == from.first && m_selected.second > from.second)
                --m_selected.second;
            else if (m_selected.first == to.first && m_selected.second >= to.second)
                ++m_selected.second;
        }));
    history->endMacro();
}

void BoardWindow::editArrangement(QString const& operation)
{
    if (operation == QLatin1String("move-panel-earlier") || operation == QLatin1String("move-panel-later")) {
        moveCurrentPanel(operation == QLatin1String("move-panel-earlier") ? -1 : 1);
        return;
    }
    bool const addingScene = operation == QLatin1String("new-scene");
    if (addingScene && m_stage->canvas()->textEntryActive() && m_document.panel(m_selected.first, m_selected.second)) {
        auto const& project = m_document.project();
        if (m_document.canAddShot(QString::number(project.shots.size() + 1), defaultPanelFrames(project.fps))) {
            statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before creating a scene."), 4000);
            return;
        }
    }
    bool const duplicatingScene = operation == QLatin1String("duplicate-scene");
    if (duplicatingScene && m_stage->canvas()->textEntryActive()) {
        auto const [shot, panel] = m_selected;
        if (m_document.panel(shot, panel) && m_document.canDuplicateShot(shot)) {
            statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before duplicating a scene."), 4000);
            return;
        }
    }
    bool const addingPanel = operation == QLatin1String("new-panel");
    if (addingPanel && m_stage->canvas()->textEntryActive()) {
        auto const [shot, panel] = m_selected;
        if (m_document.panel(shot, panel) && m_document.canAddPanel(shot, defaultPanelFrames(m_document.project().fps))) {
            statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before creating a panel."), 4000);
            return;
        }
    }
    bool const duplicatingPanel = operation == QLatin1String("duplicate-panel");
    if (duplicatingPanel && m_stage->canvas()->textEntryActive()
        && m_document.canDuplicatePanel(m_selected.first, m_selected.second)) {
        // Selecting the new copy would replace the scratch scene that owns the editor.
        statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before duplicating a panel."), 4000);
        return;
    }
    bool const splittingScene = operation == QLatin1String("split-scene");
    if (splittingScene && m_stage->canvas()->textEntryActive()) {
        auto const [shot, panel] = m_selected;
        if (panel > 0 && m_document.panel(shot, panel)) {
            statusBar()->showMessage(tr("Use Go to Stage to finish or cancel the text before splitting a scene."), 4000);
            return;
        }
    }
    bool const removingScene = operation == QLatin1String("remove-scene");
    if ((removingScene || operation == QLatin1String("remove-panel")) && m_stage->canvas()->textEntryActive()) {
        auto const [shot, panel] = m_selected;
        auto const& shots = m_document.project().shots;
        if (m_document.panel(shot, panel) && (removingScene ? shots.size() > 1 : shots[shot].panels.size() > 1)) {
            // Either removal would replace the scratch scene that owns the editor.
            statusBar()->showMessage(removingScene
                ? tr("Use Go to Stage to finish or cancel the text before deleting a scene.")
                : tr("Use Go to Stage to finish or cancel the text before deleting a panel."), 4000);
            return;
        }
    }
    m_playback->stop();
    auto const [shot, panel] = m_selected;
    auto const& project = m_document.project();
    if (shot < 0 || shot >= project.shots.size() || panel < 0 || panel >= project.shots[shot].panels.size())
        return;
    int const frames = defaultPanelFrames(project.fps);
    if (addingScene) {
        if (m_document.addShot(QString::number(project.shots.size() + 1), frames, shot))
            selectPanel(shot + 1, 0);
    } else if (duplicatingScene) {
        if (m_document.duplicateShot(shot))
            selectPanel(shot + 1, panel);
    } else if (removingScene) {
        if (m_document.removeShot(shot))
            selectPanel(std::min(shot, int(m_document.project().shots.size()) - 1), 0);
    } else if (splittingScene) {
        if (m_document.splitShot(shot, panel))
            selectPanel(shot + 1, 0);
    } else if (addingPanel) {
        if (m_document.addPanel(shot, frames, panel))
            selectPanel(shot, panel + 1);
    } else if (duplicatingPanel) {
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

BoardWindow::PanelDropState BoardWindow::panelDropState(int sourceShot, int sourcePanel, int targetShot, int targetPanel,
                                                      bool after, bool wholeScene) const
{
    if (m_document.path().isEmpty() || !m_document.panel(sourceShot, sourcePanel) || !m_document.panel(targetShot, targetPanel))
        return PanelDropState::NoMove;
    bool const moves = wholeScene ? m_document.canMoveShot(sourceShot, targetShot, after)
                                  : m_document.canMovePanel(sourceShot, sourcePanel, targetShot, targetPanel, after);
    if (!moves)
        return PanelDropState::NoMove;
    if (m_playback->playing())
        return PanelDropState::Playing;
    return panelSceneMoveEditPending() ? PanelDropState::Editing : PanelDropState::Ready;
}

void BoardWindow::dropPanel(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after, bool wholeScene)
{
    switch (panelDropState(sourceShot, sourcePanel, targetShot, targetPanel, after, wholeScene)) {
    case PanelDropState::NoMove:
        return;
    case PanelDropState::Playing:
        statusBar()->showMessage(tr("Stop playback before moving a panel or scene."), 3000);
        return;
    case PanelDropState::Editing:
        statusBar()->showMessage(m_stage->canvas()->textEntryActive()
            ? tr("Use Go to Stage to finish or cancel the text before moving a panel or scene.")
            : tr("Finish the current edit before moving a panel or scene."), 4000);
        return;
    case PanelDropState::Ready:
        break;
    }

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
