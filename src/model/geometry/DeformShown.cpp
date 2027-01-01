// Eclipse - what a layer shows once deformed: game bone chains, drawings bent on bones and ridden.
#include "model/geometry/Deform.h"

#include "model/geometry/Model3D.h"

#include <QPainterPath>
#include <QPainterPathStroker>
#include <QTransform>
#include <QVarLengthArray>

#include <algorithm>
#include <cmath>
#include "model/geometry/DeformShared.h"

namespace Deform {

// Everything of a drawing moved by `t`.
static void transformAll(Drawing& drawing, QTransform const& t)
{
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        for (Fill& fill : drawing.fillsOf(sheet))
            fill.transform(t);
        for (Stroke& stroke : drawing.strokesOf(sheet))
            stroke.transform(t);
    }
    for (Picture& picture : drawing.pictures)
        picture.transform(t);
}

namespace {

bool gameChain(Scene const& scene, int layer, int frame, QVector<int>& chain, QVector<QPointF>& joints, QVector<double>& bend, QTransform& into)
{
    chain.clear();
    joints.clear();
    bend.clear();
    for (int b = scene.parentIndex(layer), guard = 0; b >= 0 && guard < 64 && scene.layers[b].kind == Layer::Bone; b = scene.parentIndex(b), ++guard)
        chain.push_back(b);
    if (chain.isEmpty())
        return false;
    std::reverse(chain.begin(), chain.end());      // from the first bone to the last
    auto local = [&scene](int l, int f) { return scene.layers[l].matrixFor(scene.poseOf(l, f)); };
    QVector<QTransform> toRoot(chain.size());
    for (int i = 0; i < chain.size(); ++i)
        toRoot[i] = i == 0 ? QTransform() : local(chain[i], 0) * toRoot[i - 1];
    into = local(layer, frame) * toRoot.last();
    for (int i = 0; i < chain.size(); ++i) {
        Layer const& bone = scene.layers[chain[i]];
        joints.push_back(toRoot[i].map(bone.pivot));
        bend.push_back(scene.poseOf(chain[i], frame).rotation - scene.poseOf(chain[i], 0).rotation);
    }
    Layer const& last = scene.layers[chain.last()];
    joints.push_back(toRoot.last().map(last.pivot + QPointF(last.boneLength, 0.0)));
    return true;
}

}  // namespace

QVector<QPointF> gameBoneJoints(Scene const& scene, int layer, int frame)
{
    QVector<int> chain;
    QVector<QPointF> joints;
    QVector<double> bend;
    QTransform into;
    if (layer < 0 || layer >= scene.layers.size() || !gameChain(scene, layer, frame, chain, joints, bend, into) || !into.isInvertible())
        return {};
    QTransform const back = into.inverted();
    for (QPointF& j : joints)
        j = back.map(j);
    return joints;
}

Drawing bentOnBones(Scene const& scene, int layer, int frame, Drawing const& drawing)
{
    if (layer < 0 || layer >= scene.layers.size() || !scene.layers[layer].bendOnBones || scene.turned(layer, frame))
        return drawing;
    QVector<int> chain;
    QVector<QPointF> joints;
    QVector<double> bend;
    QTransform into;
    if (!gameChain(scene, layer, frame, chain, joints, bend, into) || !isBent(joints, bend))
        return drawing;
    int const root = chain.first();
    // The weights painted on the drawing, where the drawing is taken to.
    QVector<SkinDab> skin = scene.layers[layer].skin;
    double const grow = std::sqrt(std::abs(into.determinant()));
    for (SkinDab& d : skin) {
        d.at = into.map(d.at);
        d.radius *= grow;
    }
    // The first bone where it is on this frame, but turned as on frame 0: its turning is in the bending.
    PoseOverride over;
    over.layer = root;
    over.frame = frame;
    Pose held = scene.poseOf(root, frame);
    held.rotation = scene.poseOf(root, 0).rotation;
    over.hasMatrix = true;      // (so that nothing the bone follows turns it again)
    over.matrix = scene.layers[root].matrixFor(held, scene.pivotOf(root, frame));
    QTransform const rootNow = scene.worldTransform(root, frame, &over), here = scene.worldTransform(layer, frame);
    if (!here.isInvertible())
        return drawing;
    Drawing out = drawing;
    transformAll(out, into);
    out = deform(out, joints, bend, scene.layers[layer].jointSmoothness, skin);
    transformAll(out, rootNow * here.inverted());
    return out;
}

Drawing ridden(Scene const& scene, int layer, int frame, Drawing const& drawing)
{
    if (layer < 0 || layer >= scene.layers.size())
        return drawing;
    Drawing out = bentOnBones(scene, layer, frame, drawing);
    QTransform const own = scene.worldTransform(layer, frame);
    int guard = 0;
    for (int a = scene.parentIndex(layer); a >= 0 && guard < 64; a = scene.parentIndex(a), ++guard) {
        Layer const& up = scene.layers[a];
        if (!up.hasWarp())
            continue;
        Pose const pose = scene.poseOf(a, frame);
        if (!isWarped(up.warp, up.warpClosed, pose.warp))
            continue;
        // Into the coordinates of that layer, where its deformer lies; reshaped there; and back.
        QTransform const there = scene.worldTransform(a, frame);
        if (!there.isInvertible())
            continue;
        QTransform const into = own * there.inverted();
        if (!into.isInvertible())
            continue;
        transformAll(out, into);
        out = warp(out, up.warp, up.warpClosed, pose.warp);
        transformAll(out, into.inverted());
    }
    return out;
}

Drawing shown(Drawing const& drawing, Layer const& layer, Pose const& pose, int index)
{
    if (!pose.points.isEmpty()) {
        if (index < 0 && &drawing >= layer.drawings.constData() && &drawing < layer.drawings.constData() + layer.drawings.size())
            index = int(&drawing - layer.drawings.constData());
        if (movesPoints(pose.points, index)) {
            Pose rest = pose;
            rest.points.clear();
            return shown(movedPoints(drawing, index, pose.points), layer, rest);
        }
    }
    if (!drawing.model.isEmpty()) {
        // A 3D model: a picture of it, turned as the layer is, under whatever is drawn over it.
        Drawing out = drawing;
        out.model.clear();
        // (The drawing's own turn first, then the layer's.)
        Model3D::Look look = drawing.modelLook;
        look.rotX += pose.rotX;
        look.rotY += pose.rotY;
        if (Picture picture; Model3D::picture(drawing.model, look, picture)) {
            picture.transform(QTransform::fromScale(drawing.modelScale, drawing.modelScale)
                              * QTransform::fromTranslate(drawing.modelCentre.x(), drawing.modelCentre.y()));
            out.pictures.prepend(picture);
        }
        return shown(out, layer, pose);
    }
    ChainOptions const options = optionsOf(layer, pose);
    QVector<QPointF> const& chain = drawing.rig.size() >= 2 ? drawing.rig : layer.bones;
    bool const warped = isWarped(layer.warp, layer.warpClosed, pose.warp) && pose.deform > 0.0;
    bool const bent = (isBent(chain, pose.bend) || (!layer.chainScale.plain() && chain.size() >= 2)) && pose.deform > 0.0;
    bool const pointed = isHandled(layer.pointDeformer, pose.handles) && pose.deform > 0.0;
    if (!warped && !bent && !pointed)
        return drawing;
    // (Enable Deformation part way: the deformers' points moved part of the way too.)
    QVector<QPointF> moved = pose.warp, handles = pose.handles;
    if (pose.deform < 1.0) {
        for (QPointF& m : moved)
            m *= pose.deform;
        for (QPointF& h : handles)
            h *= pose.deform;
    }
    // First the point deformer, then the curve deformer, then the bones.
    Drawing const first = pointed ? handled(drawing, layer.pointDeformer, handles) : drawing;
    if (!warped && !bent)
        return first;
    if (!bent)
        return warp(first, layer.warp, layer.warpClosed, moved, layer.warpCurve, layer.warpIntervals);
    if (!warped)
        return deform(first, chain, pose.bend, layer.jointSmoothness, layer.skin, &options);
    return deform(warp(first, layer.warp, layer.warpClosed, moved, layer.warpCurve, layer.warpIntervals), chain, pose.bend, layer.jointSmoothness, layer.skin, &options);
}

}  // namespace Deform
