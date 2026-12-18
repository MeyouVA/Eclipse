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
