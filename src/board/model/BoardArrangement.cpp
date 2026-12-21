#include "board/model/BoardDocument.h"

#include <QSet>

QString BoardDocument::uniqueShotName(QString const& base) const
{
    QSet<QString> names;
    for (auto const& shot : m_project.shots)
        names.insert(shot.name.toCaseFolded());
    QString name = base;
    for (int number = 2; names.contains(name.toCaseFolded()); ++number)
        name = tr("%1 (%2)").arg(base).arg(number);
    return name;
}

bool BoardDocument::canDuplicateShot(int shot) const
{
    if (!hasPanel(shot, 0))
        return false;
    auto const& source = m_project.shots[shot];
    qint64 frames = 0;
    for (auto const& panel : source.panels)
        frames += panel.length;
    return canGrow(source.panels.size(), frames);
}

bool BoardDocument::duplicateShot(int shot)
{
    if (!canDuplicateShot(shot))
        return false;
    BoardShot copy = m_project.shots[shot];
    copy.name = uniqueShotName(copy.name);
    for (auto& panel : copy.panels) {
        panel.reviewStatus = BoardPanel::ReviewStatus::NotMarked;
        panel.reviewNote.clear();
        panel.reviewCues.clear();
        renewPanelReviewIdentity(panel);
    }
    auto next = m_project;
    next.shots.insert(shot + 1, std::move(copy));
    apply(std::move(next), tr("Duplicate Scene"));
    return true;
}

bool BoardDocument::splitShot(int shot, int firstPanel)
{
    if (firstPanel <= 0 || !hasPanel(shot, firstPanel))
        return false;
    auto next = m_project;
    auto& source = next.shots[shot];
    BoardShot tail{uniqueShotName(source.name), source.sequence, source.act, source.panels.mid(firstPanel)};
    tail.namesLocked = source.namesLocked;
    source.panels.resize(firstPanel);
    next.shots.insert(shot + 1, std::move(tail));
    apply(std::move(next), tr("Split Scene"));
    return true;
}

bool BoardDocument::canDuplicatePanel(int shot, int panel) const
{
    return hasPanel(shot, panel) && appendPanelAllowed(m_project.shots[shot].panels[panel].length);
}

bool BoardDocument::duplicatePanel(int shot, int panel)
{
    if (!canDuplicatePanel(shot, panel))
        return false;
    auto next = m_project;
    auto& panels = next.shots[shot].panels;
    BoardPanel copy = panels[panel];
    copy.reviewStatus = BoardPanel::ReviewStatus::NotMarked;
    copy.reviewNote.clear();
    copy.reviewCues.clear();
    renewPanelReviewIdentity(copy);
    panels.insert(panel + 1, std::move(copy));
    apply(std::move(next), tr("Duplicate Panel"));
    return true;
}

bool BoardDocument::splitPanel(int shot, int panel, int firstFrames)
{
    if (!hasPanel(shot, panel) || firstFrames <= 0 || firstFrames >= m_project.shots[shot].panels[panel].length
        || !canGrow(1, 0))
        return false;
    auto next = m_project;
    auto& panels = next.shots[shot].panels;
    BoardPanel tail = panels[panel];
    tail.reviewStatus = BoardPanel::ReviewStatus::NotMarked;
    tail.reviewNote.clear();
    tail.reviewCues.clear();
    renewPanelReviewIdentity(tail);
    tail.length -= firstFrames;
    tail.camera = BoardCamera::slice(panels[panel].camera, firstFrames, tail.length);
    panels[panel].camera = BoardCamera::slice(panels[panel].camera, 0, firstFrames);
    panels[panel].length = firstFrames;
    panels.insert(panel + 1, std::move(tail));
    apply(std::move(next), tr("Split Panel"));
    return true;
}

namespace {
int reorderedIndex(int source, int target, bool after)
{
    int const boundary = target + int(after);
    return boundary - int(source < boundary);
}
}

bool BoardDocument::canMoveShot(int source, int target, bool after) const
{
    return hasPanel(source, 0) && hasPanel(target, 0) && reorderedIndex(source, target, after) != source;
}

int BoardDocument::moveShot(int source, int target, bool after)
{
    if (!canMoveShot(source, target, after))
        return -1;
    int const destination = reorderedIndex(source, target, after);
    auto next = m_project;
    next.shots.move(source, destination);
    apply(std::move(next), tr("Reorder Scenes"));
    return destination;
}

bool BoardDocument::canMovePanel(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after) const
{
    return hasPanel(sourceShot, sourcePanel) && hasPanel(targetShot, targetPanel)
        && (sourceShot != targetShot || reorderedIndex(sourcePanel, targetPanel, after) != sourcePanel);
}

QPair<int, int> BoardDocument::movePanel(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after)
{
    if (!canMovePanel(sourceShot, sourcePanel, targetShot, targetPanel, after))
        return {-1, -1};

    auto next = m_project;
    BoardPanel moved = next.shots[sourceShot].panels.takeAt(sourcePanel);
    int const insertion = sourceShot == targetShot ? reorderedIndex(sourcePanel, targetPanel, after) : targetPanel + int(after);
    next.shots[targetShot].panels.insert(insertion, std::move(moved));
    if (next.shots[sourceShot].panels.isEmpty()) {
        next.shots.removeAt(sourceShot);
        targetShot -= int(sourceShot < targetShot);
    }
    apply(std::move(next), tr("Reorder Panels"));
    return {targetShot, insertion};
}
