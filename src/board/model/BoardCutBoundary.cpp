// Eclipse - roll a cut or redistribute holds without shifting their total span.
#include "board/model/BoardDocument.h"

#include <algorithm>
#include <utility>

namespace {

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
    if (before->length < 1 || before->length > maxTimingHold || after.length < 1 || after.length > maxTimingHold)
        return deny(tr("Both panels must have valid durations."));
    if (shot > 0 && left == 0 && scene.dissolve > 0)
        return deny(tr("This cut touches the scene's incoming dissolve. Choose a cut away from the dissolve."));
    if (left + 2 == scene.panels.size() && shot + 1 < m_project.shots.size() && m_project.shots[shot + 1].dissolve > 0)
        return deny(tr("This cut touches the next scene's dissolve. Choose a cut away from the dissolve."));
    if (!hasStaticStartCamera(*before) || !hasStaticStartCamera(after))
        return deny(tr("Both panels need a static camera: no camera keys, or one key on the panel's first frame."));

    int const total = before->length + after.length;
    int const minimum = std::max(1, total - maxTimingHold) - before->length;
    int const maximum = std::min(maxTimingHold, total - 1) - before->length;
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

BoardDocument::TimingPass BoardDocument::inspectTimingPass(int shot, int first, int count) const
{
    TimingPass pass;
    if (m_path.isEmpty() || !panel(shot, first)) {
        pass.issue = tr("Open a storyboard and select the first panel of the timing pass.");
        return pass;
    }
    if (m_legacy) {
        pass.issue = tr("Save this storyboard in its native format before adjusting timing.");
        return pass;
    }
    auto const& scene = m_project.shots[shot];
    if (count < minTimingPassPanels || count > maxTimingPassPanels || count > scene.panels.size() - first) {
        pass.issue = tr("Choose %1 to %2 consecutive panels in one scene.").arg(minTimingPassPanels).arg(maxTimingPassPanels);
        return pass;
    }
    for (int i = first; i < first + count; ++i) {
        auto const& item = scene.panels[i];
        if (item.length < 1 || item.length > maxTimingHold) {
            pass.issue = tr("Every panel in the timing pass must have a valid hold.");
            return pass;
        }
        pass.holds.append(item.length);
        pass.total += item.length;
        if (!hasStaticStartCamera(item) && pass.issue.isEmpty())
            pass.issue = tr("Panel %1 needs a static camera: no camera keys, or one key on its first frame.").arg(i + 1);
    }
    if (shot > 0 && first == 0 && scene.dissolve > 0)
        pass.issue = tr("This range touches the scene's incoming dissolve.");
    else if (first + count == scene.panels.size() && shot + 1 < m_project.shots.size() && m_project.shots[shot + 1].dissolve > 0)
        pass.issue = tr("This range touches the next scene's dissolve.");
    else if (pass.issue.isEmpty() && (pass.total == count || pass.total == qint64(count) * maxTimingHold))
        pass.issue = tr("There is no room to redistribute these holds without changing their total.");
    return pass;
}

bool BoardDocument::applyTimingPass(int shot, int first, QVector<int> const& reviewed, QVector<int> const& proposed)
{
    if (proposed.size() < minTimingPassPanels || proposed.size() > maxTimingPassPanels
        || proposed.size() != reviewed.size() || proposed == reviewed)
        return false;
    auto const pass = inspectTimingPass(shot, first, int(proposed.size()));
    if (!pass.issue.isEmpty() || pass.holds != reviewed)
        return false;
    qint64 total = 0;
    for (int frames : proposed) {
        if (frames < 1 || frames > maxTimingHold)
            return false;
        total += frames;
    }
    if (total != pass.total)
        return false;

    auto next = m_project;
    auto& panels = next.shots[shot].panels;
    for (int i = 0; i < proposed.size(); ++i)
        panels[first + i].length = proposed[i];
    apply(std::move(next), tr("Scene Timing Pass"));
    return true;
}
