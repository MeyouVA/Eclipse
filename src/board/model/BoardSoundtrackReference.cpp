// Eclipse - one picture grid and one source anchor, so all exported ranges agree.
#include "board/model/BoardSoundtrackReference.h"

#include "board/model/BoardProject.h"
#include "board/model/BoardProjectJson.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace BoardSoundtrackReference {
namespace {
QString say(char const* text)
{
    return QCoreApplication::translate("BoardSoundtrackReference", text);
}
}

Plan prepare(BoardSound const& sound, double fps, int displayOffset, Scope scope, Format format)
{
    Plan plan;
    plan.scope = scope;
    plan.format = format;
    auto const fail = [&](char const* issue) {
        Plan refused;
        refused.issue = say(issue);
        return refused;
    };
    if (!BoardProjectJson::validSound(sound) || sound.asset.isEmpty())
        return fail("A valid storyboard soundtrack is required.");
    if (!std::isfinite(fps) || fps < 1.0 || fps > 240.0 || displayOffset < 0 || displayOffset > BoardProject::maxStartFrame
        || scope.first < 0 || scope.end <= scope.first || scope.end > scope.boardEnd)
        return fail("Choose a nonempty range within the storyboard's frame grid.");
    if (format.rate < 8000 || format.rate > 192000 || (format.channels != 1 && format.channels != 2)
        || format.sampleFrames <= 0 || format.sampleFrames > maxPcmBytes / (2 * format.channels))
        return fail("This soundtrack is not bounded mono or stereo 16-bit PCM WAV.");
    double const perFrame = double(format.rate) / fps;
    auto const at = [perFrame](qint64 frame) { return std::llround(double(frame) * perFrame); };

    qint64 const outputFirst = at(scope.first), outputEnd = at(scope.end);
    qint64 const trim = at(sound.sourceOffset);
    if (trim >= format.sampleFrames)
        return fail("The soundtrack's source trim starts beyond the end of its WAV.");
    plan.firstDisplay = qint64(displayOffset) + scope.first + 1;
    plan.lastDisplay = qint64(displayOffset) + scope.end;
    plan.sampleFrames = outputEnd - outputFirst;
    if (plan.sampleFrames <= 0 || plan.sampleFrames > maxPcmBytes / (2 * format.channels))
        return fail("This range would exceed 96 MiB of PCM. Choose a shorter range.");

    int const clipEnd = int(qint64(sound.start) + sound.length);
    int const first = std::max(scope.first, sound.start), end = std::min(scope.end, clipEnd);
    if (sound.muted || first >= end) {
        plan.silence = sound.muted ? Plan::Silence::Muted : Plan::Silence::OutsideClip;
        plan.tail = plan.sampleFrames;
        return plan;
    }

    qint64 const boardFirst = at(first), boardEnd = at(end);
    qint64 const sourceEnd = std::min<qint64>(at(qint64(sound.sourceOffset) + sound.length), format.sampleFrames);
    // Keep the original PCM and anchor its trimmed start to the absolute clip start; never round each scope independently.
    qint64 const sourceFirst = trim + (boardFirst - at(sound.start));
    plan.copy = std::min(boardEnd - boardFirst, std::max<qint64>(0, sourceEnd - sourceFirst));
    if (!plan.copy) {
        plan.silence = Plan::Silence::AfterSource;
        plan.tail = plan.sampleFrames;
        return plan;
    }
    plan.sourceFirst = sourceFirst;
    plan.lead = boardFirst - outputFirst;
    plan.tail = plan.sampleFrames - plan.lead - plan.copy;
    return plan;
}

} // namespace BoardSoundtrackReference
