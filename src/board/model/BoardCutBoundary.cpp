// Eclipse - roll a cut without shifting either end of the pair.
#include "board/model/BoardDocument.h"

#include <algorithm>
#include <utility>

namespace {

constexpr int maxPanelLength = 1000000;

bool hasStaticStartCamera(BoardPanel const& panel)
{
    return panel.camera.isEmpty()
        || (panel.camera.size() == 1 && panel.camera.front().frame == 0 && BoardCamera::valid(panel.camera.front().pose));
}

} // namespace

BoardDocument::CutBoundary BoardDocument::inspectCutAfter(int shot, int left) const
{
    auto const deny = [](QString const& reason) {
        CutBoundary cut;
        cut.issue = reason;
        return cut;
    };
    auto const* const before = panel(shot, left);
    if (m_path.isEmpty() || !before)
        return deny(tr("Open a storyboard and select the first of the two panels."));
    if (m_legacy)
        return deny(tr("Save this storyboard in its native format before adjusting cuts."));
    auto const& scene = m_project.shots[shot];
    if (left >= scene.panels.size() - 1)
        return deny(tr("Select a panel with another panel after it in the same scene."));
    auto const& after = scene.panels[left + 1];
    if (before->length < 1 || before->length > maxPanelLength || after.length < 1 || after.length > maxPanelLength)
        return deny(tr("Both panels must have valid durations."));
    if (shot > 0 && left == 0 && scene.dissolve > 0)
        return deny(tr("This cut touches the scene's incoming dissolve. Choose a cut away from the dissolve."));
    if (left + 2 == scene.panels.size() && shot + 1 < m_project.shots.size() && m_project.shots[shot + 1].dissolve > 0)
        return deny(tr("This cut touches the next scene's dissolve. Choose a cut away from the dissolve."));
    if (!hasStaticStartCamera(*before) || !hasStaticStartCamera(after))
        return deny(tr("Both panels need a static camera: no camera keys, or one key on the panel's first frame."));

    int const total = before->length + after.length;
    int const minimum = std::max(1, total - maxPanelLength) - before->length;
    int const maximum = std::min(maxPanelLength, total - 1) - before->length;
    if (minimum == maximum)
        return deny(tr("There is no room to move this cut while keeping both panel durations valid."));
    return {before->length, after.length, minimum, maximum, {}};
}

bool BoardDocument::adjustCutAfter(int shot, int left, int by)
{
    CutBoundary const cut = inspectCutAfter(shot, left);
    if (!cut.issue.isEmpty() || by == 0 || by < cut.minimum || by > cut.maximum)
        return false;
    auto next = m_project;
    auto& panels = next.shots[shot].panels;
    panels[left].length = cut.before + by;
    panels[left + 1].length = cut.after - by;
    apply(std::move(next), tr("Adjust Cut Boundary"));
    return true;
}
