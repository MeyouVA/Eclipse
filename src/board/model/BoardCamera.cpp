#include "board/model/BoardCamera.h"
#include "board/model/BoardDocument.h"

#include <algorithm>
#include <cmath>

namespace {

bool affectedDissolve(BoardProject const& project, int shot, int panel)
{
    auto const& scene = project.shots[shot];
    auto const& item = scene.panels[panel];
    // A one-frame dissolve is entirely the new panel, with no mixed sample.
    if (shot > 0 && panel == 0 && std::min(scene.dissolve, item.length) > 1)
        return true;
    if (panel + 1 != scene.panels.size() || shot + 1 >= project.shots.size())
        return false;
    auto const& next = project.shots[shot + 1];
    return !next.panels.isEmpty() && std::min(next.dissolve, next.panels.first().length) > 1;
}

bool supportedMove(BoardCameraMove const& move)
{
    if (!BoardProject::validFormat(move.size.width(), move.size.height(), move.fps)
        || move.length < 2 || move.length > BoardCamera::maxMoveFrames || move.keys.size() < 2
        || move.keys.size() > BoardCamera::maxMoveKeys || move.keys.first().frame != 0
        || move.keys.last().frame != move.length - 1)
        return false;

    int previous = -1;
    bool motion = false;
    auto const origin = move.keys.first().pose;
    for (auto const& key : move.keys) {
        if (key.frame <= previous || !BoardCamera::valid(key.pose))
            return false;
        auto const& pose = key.pose;
        motion |= pose.offset.x() != origin.offset.x() || pose.offset.y() != origin.offset.y()
            || pose.zoom != origin.zoom || pose.rotation != origin.rotation;
        previous = key.frame;
    }
    return motion;
}

} // namespace

bool BoardCamera::valid(BoardCameraPose const& pose)
{
    return std::abs(pose.offset.x()) <= offsetLimit && std::abs(pose.offset.y()) <= offsetLimit
        && pose.zoom >= minZoom && pose.zoom <= maxZoom && std::abs(pose.rotation) <= rotationLimit;
}

qsizetype BoardCamera::lowerKey(QVector<BoardCameraKey> const& keys, int frame)
{
    auto const found = std::lower_bound(keys.cbegin(), keys.cend(), frame,
        [](BoardCameraKey const& key, int target) { return key.frame < target; });
    return found - keys.cbegin();
}

BoardCameraPose BoardCamera::poseAt(QVector<BoardCameraKey> const& keys, int frame)
{
    if (keys.isEmpty())
        return {};
    qsizetype const i = lowerKey(keys, frame);
    if (i == 0)
        return keys.first().pose;
    if (i == keys.size())
        return keys.last().pose;
    auto const& from = keys[i - 1];
    auto const& to = keys[i];
    double const t = double(frame - from.frame) / (to.frame - from.frame);
    return {{std::lerp(from.pose.offset.x(), to.pose.offset.x(), t),
             std::lerp(from.pose.offset.y(), to.pose.offset.y(), t)},
            std::lerp(from.pose.zoom, to.pose.zoom, t),
            std::lerp(from.pose.rotation, to.pose.rotation, t)};
}

QVector<BoardCameraKey> BoardCamera::slice(QVector<BoardCameraKey> const& keys, int first, int length)
{
    if (keys.isEmpty())
        return {};
    int const last = length - 1;
    auto result = keys.mid(lowerKey(keys, first), lowerKey(keys, first + length) - lowerKey(keys, first));
    for (auto& key : result)
        key.frame -= first;
    auto const beginPose = poseAt(keys, first);
    auto const endPose = poseAt(keys, first + last);
    if (result.isEmpty() || poseAt(result, 0) != beginPose)
        result.prepend({0, beginPose});
    if (poseAt(result, last) != endPose)
        result.append({last, endPose});
    return result;
}

bool BoardDocument::canSetCameraKey(int shot, int panel, int frame, BoardCameraPose const& pose) const
{
    auto const* current = this->panel(shot, panel);
    if (!current || frame < 0 || frame >= current->length || !BoardCamera::valid(pose))
        return false;
    qsizetype const i = BoardCamera::lowerKey(current->camera, frame);
    return i == current->camera.size() || current->camera[i].frame != frame || current->camera[i].pose != pose;
}

bool BoardDocument::setCameraKey(int shot, int panel, int frame, BoardCameraPose const& pose)
{
    if (!canSetCameraKey(shot, panel, frame, pose))
        return false;
    auto next = m_project;
    auto& keys = next.shots[shot].panels[panel].camera;
    qsizetype const i = BoardCamera::lowerKey(keys, frame);
    bool const exists = i < keys.size() && keys[i].frame == frame;
    if (exists)
        keys[i].pose = pose;
    else
        keys.insert(i, {frame, pose});
    apply(std::move(next), exists ? tr("Edit Camera Key") : tr("Add Camera Key"));
    return true;
}

std::optional<BoardCameraMove> BoardDocument::captureCameraMove(int shot, int panel, QString& issue) const
{
    issue.clear();
    auto const* current = this->panel(shot, panel);
    if (m_path.isEmpty() || !current) {
        issue = tr("Choose an existing source panel.");
        return std::nullopt;
    }
    if (cameraMoveTouchesDissolve(shot, panel)) {
        issue = tr("This panel's camera is used in an incoming or outgoing dissolve.");
        return std::nullopt;
    }
    BoardCameraMove const move{QSize(m_project.width, m_project.height), m_project.fps, current->length, current->camera};
    if (!supportedMove(move)) {
        issue = tr("Capture needs an ordinary moving camera with 2 to %1 keys, including the first and last frames of a hold of at most %2 frames.")
                    .arg(BoardCamera::maxMoveKeys).arg(BoardCamera::maxMoveFrames);
        return std::nullopt;
    }
    return move;
}

bool BoardDocument::cameraMoveTouchesDissolve(int shot, int panel) const
{
    return this->panel(shot, panel) && affectedDissolve(m_project, shot, panel);
}

QString BoardDocument::cameraMoveBlock(int shot, int panel, BoardCameraMove const& move) const
{
    auto const* target = this->panel(shot, panel);
    if (m_path.isEmpty() || !target)
        return tr("Choose an existing target panel.");
    if (!supportedMove(move))
        return tr("This captured camera move is outside the supported range.");
    if (move.size != QSize(m_project.width, m_project.height) || move.fps != m_project.fps)
        return tr("The move needs the same output dimensions and frame rate.");
    if (move.length != target->length)
        return tr("The move needs an exact %1-frame target hold. No keyframes are rescaled.").arg(move.length);
    if (!target->camera.isEmpty())
        return tr("The target already has camera keys. This tool never overwrites any authored key.");
    if (cameraMoveTouchesDissolve(shot, panel))
        return tr("The target's camera is used in an incoming or outgoing dissolve.");
    if (m_undo.canRedo() || (m_undo.undoLimit() > 0 && m_undo.count() >= m_undo.undoLimit()))
        return tr("Apply would discard existing Undo or Redo history, so nothing was changed.");
    return {};
}

bool BoardDocument::removeCameraKey(int shot, int panel, int frame)
{
    auto const* current = this->panel(shot, panel);
    if (!current)
        return false;
    qsizetype const i = BoardCamera::lowerKey(current->camera, frame);
    if (i == current->camera.size() || current->camera[i].frame != frame)
        return false;
    auto next = m_project;
    next.shots[shot].panels[panel].camera.removeAt(i);
    apply(std::move(next), tr("Remove Camera Key"));
    return true;
}
