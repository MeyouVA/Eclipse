// Eclipse - reading the parts of a scene from its file.
#include "model/scene/SceneReadParts.h"
#include "render/images/ImageFiles.h"
#include "model/scene/SceneWriteParts.h"

#include "model/scene/TextureBank.h"
#include "model/scene/Scene.h"
#include "model/scene/PsdRead.h"
#include <QFileInfo>
#include <QDir>
#include "model/geometry/Deform.h"
#include <QFile>
#include <QColorSpace>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace scene_read {

namespace {

template <class Object>
void readObjectState(Object& thing, QJsonObject const& o)
{
    thing.label = o["label"].toString();
    thing.hidden = o["hidden"].toBool(false);
    thing.locked = o["locked"].toBool(false);
}

}  // namespace

int textureRead(int texture)
{
    return texture >= TextureBank::kFirst || (texture >= 0 && texture <= Stroke::kTextureCount) ? texture : 0;
}

Fill fillFromJson(QJsonObject const& o)
{
    Fill f;
    f.color = QColor(o["color"].toString("#ff000000"));
    f.swatch = o["swatch"].toInt(-1);
    f.group = o["group"].toInt(0);
    f.order = o["order"].toInt(0);
    readObjectState(f, o);
    if (QJsonArray const grad = o["grad"].toArray(); grad.size() == 4) {
        f.gradPlaced = true;
        f.gradFrom = QPointF(grad[0].toDouble(), grad[1].toDouble());
        f.gradTo = QPointF(grad[2].toDouble(), grad[3].toDouble());
    }
    if (QJsonArray const seed = o["follows"].toArray(); seed.size() == 2) {
        f.follows = true;
        f.seed = QPointF(seed[0].toDouble(), seed[1].toDouble());
    }
    f.link = std::max(0, o["link"].toInt(0));
    f.texture = textureRead(o["texture"].toInt(0));
    f.textureAmount = float(std::clamp(o["textureAmount"].toDouble(1.0), 0.0, 1.0));
    f.textureCrisp = o["textureCrisp"].toBool(false);
    f.textureScale = float(std::clamp(o["textureScale"].toDouble(1.0), 0.1, 10.0));
    f.textureAligned = o["textureAligned"].toBool(true);
    f.textureSeed = quint32(o["textureSeed"].toVariant().toLongLong());
    f.textureAdditive = o["textureAdditive"].toBool(false);
    if (QJsonArray const ramp = o["textureRamp"].toArray(); ramp.size() == 2) {
        f.textureLow = float(std::clamp(ramp[0].toDouble(0.0), 0.0, 1.0));
        f.textureHigh = float(std::clamp(ramp[1].toDouble(1.0), double(f.textureLow), 1.0));
    }
    f.text = o["text"].toString();
    f.textAlign = std::clamp(o["textAlign"].toInt(0), 0, 3);
    f.textSpacing = std::clamp(o["textSpacing"].toDouble(1.0), 0.2, 10.0);
    f.textKerning = std::clamp(o["textKerning"].toInt(100), 50, 400);
    f.textIndent = std::clamp(o["textIndent"].toDouble(0.0), -10000.0, 10000.0);
    f.textFont = o["textFont"].toString();
    f.textAt = QPointF(o["textAt"].toArray().at(0).toDouble(), o["textAt"].toArray().at(1).toDouble());
    if (QJsonArray const shape = o["textShape"].toArray(); shape.size() == 4)
        f.textShape = QTransform(shape[0].toDouble(1.0), shape[1].toDouble(), shape[2].toDouble(), shape[3].toDouble(1.0), 0.0, 0.0);
    for (QJsonValue const& ov : o["outlines"].toArray()) {
        QJsonArray const pts = ov.toArray();
        QPolygonF poly;
        for (int i = 0; i + 1 < pts.size(); i += 2)
            poly.push_back(QPointF(pts[i].toDouble(), pts[i + 1].toDouble()));
        if (poly.size() >= 3)
            f.outlines.push_back(poly);
    }
    for (QJsonValue const& cv : o["contours"].toArray()) {
        Stroke contour = strokeFromJson(cv.toObject());
        contour.closed = true;
        if (contour.points.size() >= 3)
            f.contours.push_back(contour);
    }
    f.rebuild();
    return f;
}

Stroke strokeFromJson(QJsonObject const& o)
{
    Stroke s;
    s.color = QColor(o["color"].toString("#ff000000"));
    s.swatch = o["swatch"].toInt(-1);
    s.width = float(o["width"].toDouble(4.0));
    s.unpaintedWidth = float(std::clamp(o["unpaintedWidth"].toDouble(), 0.0, 10000.0));
    QString const join = o["join"].toString();
    s.join = join == QLatin1String("mitre") ? Stroke::MitreJoin : join == QLatin1String("bevel") ? Stroke::BevelJoin : Stroke::RoundJoin;
    // ("cap" was both ends at once, for a short while.)
    bool const both = o["cap"].toString() == QLatin1String("flat");
    s.capStart = both || o["capStart"].toString() == QLatin1String("flat") ? Stroke::FlatCap : Stroke::RoundCap;
    s.capEnd = both || o["capEnd"].toString() == QLatin1String("flat") ? Stroke::FlatCap : Stroke::RoundCap;
    s.curve = o["curve"].toBool(false);
    s.group = o["group"].toInt(0);
    s.order = o["order"].toInt(0);
    readObjectState(s, o);
    s.closed = o["closed"].toBool(false);
    if (QJsonArray const grad = o["grad"].toArray(); grad.size() == 4) {
        s.gradPlaced = true;
        s.gradFrom = QPointF(grad[0].toDouble(), grad[1].toDouble());
        s.gradTo = QPointF(grad[2].toDouble(), grad[3].toDouble());
    }
    s.texture = textureRead(o["texture"].toInt(0));
    s.textureAmount = float(std::clamp(o["textureAmount"].toDouble(1.0), 0.0, 1.0));
    s.textureCrisp = o["textureCrisp"].toBool(false);
    if (QJsonArray const ramp = o["textureRamp"].toArray(); ramp.size() == 2) {
        s.textureLow = float(std::clamp(ramp[0].toDouble(0.0), 0.0, 1.0));
        s.textureHigh = float(std::clamp(ramp[1].toDouble(1.0), double(s.textureLow), 1.0));
    }
    QJsonArray const pts = o["points"].toArray();
    for (int i = 0; i + 2 < pts.size(); i += 3)
        s.points.push_back({QPointF(pts[i].toDouble(), pts[i + 1].toDouble()), float(pts[i + 2].toDouble(1.0))});
    for (QJsonValue const& c : o["corners"].toArray())
        if (c.toInt(-1) >= 0 && c.toInt() < s.points.size())
            s.points[c.toInt()].corner = true;
    QJsonArray const handles = o["handles"].toArray();
    for (int i = 0; i + 4 < handles.size(); i += 5) {
        int const index = handles[i].toInt(-1);
        if (index < 0 || index >= s.points.size())
            continue;
        s.points[index].handles = true;
        s.points[index].in = QPointF(handles[i + 1].toDouble(), handles[i + 2].toDouble());
        s.points[index].out = QPointF(handles[i + 3].toDouble(), handles[i + 4].toDouble());
    }
    QJsonArray const leans = o["lean"].toArray(), opacities = o["opacity"].toArray();
    for (int i = 0; i + 1 < leans.size(); i += 2)
        if (int const index = leans[i].toInt(-1); index >= 0 && index < s.points.size())
            s.points[index].lean = float(std::clamp(leans[i + 1].toDouble(), -1.0, 1.0));
    QJsonArray const joints = o["joints"].toArray();
    for (int i = 0; i + 1 < joints.size(); i += 2)
        if (int const index = joints[i].toInt(-1); index >= 0 && index < s.points.size())
            s.points[index].joint = std::max(0, joints[i + 1].toInt());
    for (int i = 0; i + 1 < opacities.size(); i += 2)
        if (int const index = opacities[i].toInt(-1); index >= 0 && index < s.points.size())
            s.points[index].opacity = float(std::clamp(opacities[i + 1].toDouble(1.0), 0.0, 1.0));
    QJsonArray const thick = o["thickness"].toArray();
    double const most = std::max(0, s.pieces());
    for (int i = 0; i + 2 < thick.size(); i += 3) {
        ThicknessPoint key;
        key.at = std::clamp(thick[i].toDouble(), 0.0, most);
        key.left = float(std::clamp(thick[i + 1].toDouble(1.0), 0.0, 100.0));
        key.right = float(std::clamp(thick[i + 2].toDouble(1.0), 0.0, 100.0));
        if (s.thickness.isEmpty() || key.at > s.thickness.last().at)
            s.thickness.push_back(key);
    }
    QJsonArray const more = o["thicknessMore"].toArray();
    for (int i = 0; i + 3 < more.size(); i += 4)
        if (int const k = more[i].toInt(-1); k >= 0 && k < s.thickness.size()) {
            s.thickness[k].interpolation = std::clamp(more[i + 1].toInt(0), 0, int(ThicknessPoint::InterpolationCount) - 1);
            s.thickness[k].origLeft = float(std::clamp(more[i + 2].toDouble(-1.0), -1.0, 100.0));
            s.thickness[k].origRight = float(std::clamp(more[i + 3].toDouble(-1.0), -1.0, 100.0));
        }
    s.link = std::max(0, o["link"].toInt(0));
    return s;
}

QString found(QString const& folder, QString const& file, QString const& relative)
{
    if (folder.isEmpty() || relative.isEmpty() || QFileInfo::exists(file))
        return file;
    QString const beside = QDir::cleanPath(QDir(folder).absoluteFilePath(relative));
    return QFileInfo::exists(beside) ? beside : file;
}

QVector<QPair<QString, QString>> pairsFromJson(QJsonArray const& array)
{
    QVector<QPair<QString, QString>> pairs;
    for (QJsonValue const& value : array)
        if (value.toArray().size() == 2 && !value.toArray().at(0).toString().isEmpty())
            pairs.push_back({value.toArray().at(0).toString(), value.toArray().at(1).toString()});
    return pairs;
}

QVector<Backdrop> backdropsFromJson(QJsonArray const& array)
{
    QVector<Backdrop> out;
    for (QJsonValue const& value : array) {
        QJsonObject const o = value.toObject();
        QJsonArray const r = o["rect"].toArray();
        if (r.size() != 4)
            continue;
        Backdrop b;
        b.group = o["group"].toInt(0);
        b.rect = QRectF(r[0].toDouble(), r[1].toDouble(), std::max(20.0, r[2].toDouble()), std::max(20.0, r[3].toDouble()));
        b.title = o["title"].toString();
        b.text = o["text"].toString();
        if (QColor const c(o["color"].toString()); c.isValid())
            b.color = c;
        b.titleSize = std::clamp(o["titleSize"].toInt(14), 6, 72);
        out.push_back(b);
    }
    return out;
}

int effectTypeOf(QString const& name)
{
    for (int t = Effect::GaussianBlur; t < Effect::TypeCount; ++t)
        if (name == QLatin1String(scene_write::effectTypeName(Effect::Type(t))))
            return t;
    return -1;
}

bool effectFromJson(QJsonObject const& eo, Effect& e)
{
    QString const type = eo["type"].toString();
    if (type == QLatin1String("blur"))
        e.type = Effect::Blur;
    else if (type == QLatin1String("tint"))
        e.type = Effect::Tint;
    else if (type == QLatin1String("cutter"))
        e.type = Effect::Cutter;
    else if (type == QLatin1String("glow"))
        e.type = Effect::Glow;
    else if (type == QLatin1String("shadow"))
        e.type = Effect::Shadow;
    else if (type == QLatin1String("particles"))
        e.type = Effect::Particles;
    else if (type == QLatin1String("transparency"))
        e.type = Effect::Transparency;
    else if (type == QLatin1String("directionalBlur"))
        e.type = Effect::DirectionalBlur;
    else if (type == QLatin1String("hueSaturation"))
        e.type = Effect::HueSaturation;
    else if (type == QLatin1String("brightnessContrast"))
        e.type = Effect::BrightnessContrast;
    else if (type == QLatin1String("grain"))
        e.type = Effect::Grain;
    else if (type == QLatin1String("radialBlur"))
        e.type = Effect::RadialBlur;
    else if (type == QLatin1String("colourScale"))
        e.type = Effect::ColourScale;
    else if (type == QLatin1String("negate"))
        e.type = Effect::Negate;
    else if (type == QLatin1String("median"))
        e.type = Effect::Median;
    else if (type == QLatin1String("ripple"))
        e.type = Effect::Ripple;
    else if (type == QLatin1String("tone"))
        e.type = Effect::Tone;
    else if (type == QLatin1String("highlight"))
        e.type = Effect::Highlight;
    else if (type == QLatin1String("bloom"))
        e.type = Effect::Bloom;
    else if (type == QLatin1String("pixelate"))
        e.type = Effect::Pixelate;
    else if (type == QLatin1String("turbulence"))
        e.type = Effect::Turbulence;
    else if (type == QLatin1String("matteGenerator"))
        e.type = Effect::MatteGenerator;
    else if (type == QLatin1String("blackWhite"))
        e.type = Effect::BlackWhite;
    else if (type == QLatin1String("matteResize"))
        e.type = Effect::MatteResize;
    else if (type == QLatin1String("matteBlur"))
        e.type = Effect::MatteBlur;
    else if (type == QLatin1String("gradient"))
        e.type = Effect::Gradient;
    else if (type == QLatin1String("channelSelector"))
        e.type = Effect::ChannelSelector;
    else if (type == QLatin1String("crop"))
        e.type = Effect::Crop;
    else if (type == QLatin1String("removeTransparency"))
        e.type = Effect::RemoveTransparency;
    else if (type == QLatin1String("matteComposite"))
        e.type = Effect::MatteComposite;
    else if (type == QLatin1String("blending"))
        e.type = Effect::Blending;
    else if (type == QLatin1String("variableBlur"))
        e.type = Effect::VariableBlur;
    else if (type == QLatin1String("motionBlur"))
        e.type = Effect::MotionBlur;
    else if (type == QLatin1String("fieldChart"))
        e.type = Effect::FieldChart;
    else if (type == QLatin1String("colourCurves"))
        e.type = Effect::ColourCurves;
    else if (type == QLatin1String("focus"))
        e.type = Effect::Focus;
    else if (type == QLatin1String("applyPeg"))
        e.type = Effect::ApplyPeg;
    else if (type == QLatin1String("scaleOutput"))
        e.type = Effect::ScaleOutput;
    else if (type == QLatin1String("glue"))
        e.type = Effect::Glue;
    else if (type == QLatin1String("script"))
        e.type = Effect::Script;
    else if (type == QLatin1String("external"))
        e.type = Effect::External;
    else if (type == QLatin1String("applyCamera"))
        e.type = Effect::ApplyCamera;
    else if (type == QLatin1String("genericComposite"))
        e.type = Effect::GenericComposite;
    else if (type == QLatin1String("layerSelector"))
        e.type = Effect::LayerSelector;
    else if (type == QLatin1String("chromaKey"))
        e.type = Effect::ChromaKey;
    else if (type == QLatin1String("differenceKeyer"))
        e.type = Effect::DifferenceKeyer;
    else if (type == QLatin1String("luminanceThreshold"))
        e.type = Effect::LuminanceThreshold;
    else if (type == QLatin1String("imageSwitch"))
        e.type = Effect::ImageSwitch;
    else if (type == QLatin1String("visibility"))
        e.type = Effect::Visibility;
    else if (int const newer = effectTypeOf(type); newer >= 0)
        e.type = Effect::Type(newer);
    else
        return false;  // an effect of a newer version: left out rather than guessed at
    e.enabled = eo["enabled"].toBool(true);
    e.amount = std::max(0.0, eo["amount"].toDouble());
    e.animated = eo["animated"].toBool(false);
    if (e.type == Effect::Particles) {
        e.life = std::clamp(eo["life"].toInt(24), 1, 600);
        e.speed = eo["speed"].toDouble(6.0);
        e.spread = std::clamp(eo["spread"].toDouble(60.0), 0.0, 360.0);
        e.direction = eo["direction"].toDouble(90.0);
        e.gravity = eo["gravity"].toDouble(0.3);
        e.seed = eo["seed"].toInt(1);
        e.endSize = std::clamp(eo["endSize"].toDouble(1.0), 0.0, 20.0);
        e.followLayer = eo["follow"].toBool(false);
        e.endColor = eo.contains("endColor") ? QColor(eo["endColor"].toString()) : QColor();
        e.wind = eo["wind"].toDouble(0.0);
        e.spin = std::clamp(eo["spin"].toDouble(0.0), 0.0, 360.0);
        e.regionWidth = std::max(0.0, eo["regionW"].toDouble(0.0));
        e.regionHeight = std::max(0.0, eo["regionH"].toDouble(0.0));
        e.regionShape = std::clamp(eo["regionShape"].toInt(0), 0, 3);
        e.floor = std::max(0.0, eo["floor"].toDouble(0.0));
        e.bounce = std::clamp(eo["bounce"].toDouble(0.5), 0.0, 1.0);
        e.walls = std::max(0.0, eo["walls"].toDouble(0.0));
    }
    if (e.type == Effect::DirectionalBlur || e.type == Effect::Focus)
        e.direction = eo["direction"].toDouble(0.0);
    if (e.type == Effect::Ripple)
        e.direction = std::max(2.0, eo["direction"].toDouble(60.0));
    if (e.type == Effect::Turbulence)
        e.direction = std::max(2.0, eo["direction"].toDouble(40.0));
    if (e.type == Effect::MatteGenerator)
        e.direction = std::max(0.0, eo["direction"].toDouble(0.0));
    if (e.type == Effect::Gradient) {
        e.direction = eo["direction"].toDouble(90.0);
        e.endColor = QColor(eo["endColor"].toString(QStringLiteral("#ffc83c8c")));
    }
    if (e.type == Effect::Grain)
        e.seed = eo["seed"].toInt(1);
    e.hue = std::clamp(eo["hue"].toDouble(0.0), -180.0, 180.0);
    e.saturation = std::clamp(eo["saturation"].toDouble(0.0), -100.0, 100.0);
    e.lightness = std::clamp(eo["lightness"].toDouble(0.0), -100.0, 100.0);
    e.brightness = std::clamp(eo["brightness"].toDouble(0.0), -100.0, 100.0);
    e.contrast = std::clamp(eo["contrast"].toDouble(0.0), -100.0, 100.0);
    e.offset = QPointF(eo["dx"].toDouble(), eo["dy"].toDouble());
    e.color = QColor(eo["color"].toString("#ff000000"));
    e.matte = eo["matte"].toInt(0);
    e.invert = eo["invert"].toBool(false);
    e.truckFactor = eo["truckFactor"].toBool(false);
    e.cameraViewpoint = eo["cameraViewpoint"].toBool(true);
    e.flattenDepth = eo["flattenDepth"].toBool(false);
    e.channel = std::clamp(eo["channel"].toInt(0), 0, 3);
    if (QJsonArray const area = eo["area"].toArray(); area.size() == 4)
        e.area = QRectF(area[0].toDouble(), area[1].toDouble(), std::max(0.0, area[2].toDouble()), std::max(0.0, area[3].toDouble()));
    e.blendMode = std::clamp(eo["blendMode"].toInt(1), 0, int(Layer::BlendCount) - 1);
    e.colourOperation = std::clamp(eo["colourOperation"].toInt(0), 0, 9);
    e.alphaOperation = std::clamp(eo["alphaOperation"].toInt(0), 0, 5);
    if (QJsonArray const intensity = eo["intensity"].toArray(); intensity.size() == 3)
        for (int c = 0; c < 3; ++c)
            e.intensity[c] = std::clamp(intensity[c].toDouble(1.0), 0.0, 10.0);
    e.sheets = eo["sheets"].toInt(0xf) & 0xf;
    e.softness = std::clamp(eo["softness"].toDouble(e.softness), 0.0, 1.0);
    e.clipBlack = std::clamp(eo["clipBlack"].toDouble(0.0), 0.0, 1.0);
    e.clipWhite = std::clamp(eo["clipWhite"].toDouble(1.0), 0.0, 1.0);
    e.spill = std::clamp(eo["spill"].toDouble(0.0), 0.0, 1.0);
    e.showInViews = eo["showInViews"].toBool(true);
    e.showInRender = eo["showInRender"].toBool(true);
    if (e.type == Effect::Script || e.type == Effect::External || e.type == Effect::BurnIn)
        e.text = eo["text"].toString();
    if (e.type == Effect::ColourSpace) {
        e.fromSpace = eo["from"].toString();
        e.toSpace = eo["to"].toString();
    }
    if (e.type == Effect::LookUpTable)
        e.file = eo["file"].toString();
    QJsonObject const values = eo["values"].toObject();
    for (auto v = values.constBegin(); v != values.constEnd(); ++v)
        e.setValue(v.key(), v.value().toDouble());
    for (QJsonValue const& ov : eo["overrides"].toArray())
        if (QJsonArray const o = ov.toArray(); o.size() == 2 && QColor(o[1].toString()).isValid())
            e.overrides.push_back(qMakePair(o[0].toInt(), QColor(o[1].toString())));
    for (QJsonValue const& ov : eo["overrideImages"].toArray())
        if (QJsonArray const o = ov.toArray(); o.size() == 2 && !o[1].toString().isEmpty())
            e.overrideImages.insert(o[0].toInt(), o[1].toString());
    QJsonArray const curves = eo["curves"].toArray();
    for (int c = 0; c < 4 && c < curves.size(); ++c)
        for (QJsonValue const& v : curves[c].toArray())
            if (QJsonArray const p = v.toArray(); p.size() == 2)
                e.curves[c].push_back(QPointF(std::clamp(p[0].toDouble(), 0.0, 1.0), std::clamp(p[1].toDouble(), 0.0, 1.0)));
    return true;
}

Drawing drawingFromJson(QJsonValue const& dv, QString const& folder, QHash<QString, QImage> const& images)
{
    Drawing d;
    // Version 1 stored a drawing as a bare array of strokes.
    QJsonArray const strokes = dv.isArray() ? dv.toArray() : dv.toObject()["strokes"].toArray();
    for (QJsonValue const& sv : strokes)
        d.strokes.push_back(strokeFromJson(sv.toObject()));
    for (QJsonValue const& fv : dv.toObject()["fills"].toArray())
        d.fills.push_back(fillFromJson(fv.toObject()));
    d.pinned = dv.toObject()["pinned"].toBool(false);
    d.name = dv.toObject()["name"].toString();
    if (QString const model = dv.toObject()["model"].toString(); !model.isEmpty())
        d.model = found(folder, model, dv.toObject()["modelRelative"].toString());
    if (QJsonArray const centre = dv.toObject()["modelCentre"].toArray(); centre.size() == 2)
        d.modelCentre = QPointF(centre[0].toDouble(), centre[1].toDouble());
    d.modelScale = std::clamp(dv.toObject()["modelScale"].toDouble(1.0), 0.01, 100.0);
    if (dv.toObject().contains("model3d"))
        d.modelLook = Model3D::lookFromJson(dv.toObject()["model3d"].toObject());
    d.set = dv.toObject()["set"].toString();
    if (QJsonArray const rig = dv.toObject()["rig"].toArray(); rig.size() >= 4)
        for (int i = 0; i + 1 < rig.size(); i += 2)
            d.rig.push_back(QPointF(rig[i].toDouble(), rig[i + 1].toDouble()));
    d.mark = std::clamp(dv.toObject()["mark"].toInt(0), 0, int(Drawing::InBetweenMark));
    d.scanInfo = dv.toObject()["scanInfo"].toString();
    if (QJsonArray const t = dv.toObject()["trace"].toArray(); t.size() == 6)
        d.trace = QTransform(t[0].toDouble(), t[1].toDouble(), t[2].toDouble(), t[3].toDouble(), t[4].toDouble(), t[5].toDouble());
    if (QJsonArray const p = dv.toObject()["pivot"].toArray(); p.size() == 2) {
        d.pivotSet = true;
        d.pivot = QPointF(p[0].toDouble(), p[1].toDouble());
    }
    for (QJsonValue const& pv : dv.toObject()["pictures"].toArray()) {
        QJsonObject const po = pv.toObject();
        Picture p;
        p.file = found(folder, po["file"].toString(), po["relative"].toString());
        p.linked = po["linked"].toBool(false);
        p.ownProfile = po["ownProfile"].toBool(false);
        p.colourSpace = po["colourSpace"].toString();
        p.painted = po["painted"].toBool(false);
        p.sheet = std::clamp(po["sheet"].toInt(Drawing::LineSheet), 0, Drawing::SheetCount - 1);
        p.order = po["order"].toInt(-1);
        readObjectState(p, po);
        for (QJsonValue const& rv : po["clip"].toArray()) {
            QJsonArray const points = rv.toArray();
            QPolygonF ring;
            for (int i = 0; i + 1 < points.size(); i += 2)
                ring << QPointF(points[i].toDouble(), points[i + 1].toDouble());
            if (ring.size() >= 3)
                p.clip.push_back(ring);
        }
        p.size = QSize(po["width"].toInt(), po["height"].toInt());
        QJsonArray const m = po["placement"].toArray();
        if (m.size() == 9)
            p.placement = QTransform(m[0].toDouble(), m[1].toDouble(), m[2].toDouble(), m[3].toDouble(), m[4].toDouble(), m[5].toDouble(),
                                     m[6].toDouble(), m[7].toDouble(), m[8].toDouble());
        if (p.linked)
            p.image = readPictureFile(p.file, p.ownProfile, po["sourceFrame"].toInt());
        else if (po.contains("image"))
            p.image = images.value(po["image"].toString());
        else
            p.image=ImageFiles::decodeEmbedded(QByteArray::fromBase64(po["png"].toString().toLatin1()));
        if (!p.image.isNull() && p.size.isEmpty())
            p.size = p.image.size();
        p.sourceFrame=std::max(0,po["sourceFrame"].toInt());
        if (!p.size.isEmpty())
            d.pictures.push_back(p);
    }
    for (QJsonValue const& sv : dv.toObject()["colourStrokes"].toArray())
        d.colourStrokes.push_back(strokeFromJson(sv.toObject()));
    for (QJsonValue const& fv : dv.toObject()["colourFills"].toArray())
        d.colourFills.push_back(fillFromJson(fv.toObject()));
    for (int sheet : {int(Drawing::UnderlaySheet), int(Drawing::OverlaySheet)}) {
        for (QJsonValue const& sv : dv.toObject()[sheet == Drawing::UnderlaySheet ? "underlayStrokes" : "overlayStrokes"].toArray())
            d.strokesOf(sheet).push_back(strokeFromJson(sv.toObject()));
        for (QJsonValue const& fv : dv.toObject()[sheet == Drawing::UnderlaySheet ? "underlayFills" : "overlayFills"].toArray())
            d.fillsOf(sheet).push_back(fillFromJson(fv.toObject()));
    }
    return d;
}

Layer layerFromJson(QJsonObject const& lo, QString const& folder, QHash<QString, QImage> const& images, int frameCount, double width, double height)
{
    Layer layer;
    layer.name = lo["name"].toString("Layer");
    layer.metadata = pairsFromJson(lo["metadata"].toArray());
    layer.visible = lo["visible"].toBool(true);
    layer.locked = lo["locked"].toBool(false);
    layer.solo = lo["solo"].toBool(false);
    layer.onion = lo["onion"].toBool(false);
    for (QJsonValue const& pv : lo["paletteOverrides"].toArray())
        layer.paletteOverrides.push_back(pv.toInt());
    layer.tagged = lo["tagged"].toBool(false);
    layer.thumbnails = lo["thumbnails"].toBool(false);
    layer.embeddedPivot = std::clamp(lo["embeddedPivot"].toInt(0), 0, int(Layer::PivotOnParentPeg));
    layer.separatePosition = lo["separatePosition"].toBool(false);
    if (QJsonObject const glue = lo["glue"].toObject(); !glue.isEmpty()) {
        layer.glue = true;
        layer.glueRadius = std::clamp(glue["radius"].toInt(24), 1, 2000);
        layer.glueAngle = glue["angle"].toDouble(0.0);
    }
    layer.separateScale = lo["separateScale"].toBool(true);
    layer.ignoreParentScale = lo["ignoreParentScale"].toBool(false);
    layer.cameraAlignment = std::clamp(lo["cameraAlignment"].toInt(Layer::AlignNormal), 0, int(Layer::AlignmentCount) - 1);
    if (QJsonArray const limits = lo["angleLimits"].toArray(); limits.size() == 2) {
        layer.angleLimited = true;
        layer.minAngle = limits[0].toDouble();
        layer.maxAngle = limits[1].toDouble();
    }
    layer.animatable = lo["animatable"].toBool(true);
    layer.columnHidden = lo["columnHidden"].toBool(false);
    layer.columnWidth = std::clamp(lo["columnWidth"].toInt(0), 0, 1000);
    layer.columnCollapsed = lo["columnCollapsed"].toBool(false);
    for (QJsonValue const& nv : lo["notes"].toArray())
        if (QJsonArray const note = nv.toArray(); note.size() == 2 && note.at(0).toInt(-1) >= 0)
            layer.notes.insert(note.at(0).toInt(), note.at(1).toString());
    for (QJsonValue const& iv : lo["ink"].toArray()) {
        QJsonObject const io = iv.toObject();
        AnnotationInk mark;
        mark.colour = QColor(io["colour"].toString("#ff000000"));
        mark.width = std::clamp(io["width"].toDouble(2.0), 0.5, 50.0);
        QJsonArray const points = io["points"].toArray();
        for (int i = 0; i + 1 < points.size(); i += 2)
            mark.points.push_back(QPointF(points.at(i).toDouble(), points.at(i + 1).toDouble()));
        if (!mark.points.isEmpty())
            layer.ink.push_back(mark);
    }
    for (QJsonValue const& pv : lo["pictures"].toArray()) {
        QJsonObject const po = pv.toObject();
        AnnotationPicture picture;
        picture.frame = std::max(0, po["frame"].toInt(0));
        picture.frames = std::clamp(po["frames"].toInt(4), 1, 100000);
        picture.png = QByteArray::fromBase64(po["png"].toString().toLatin1());
        if (!picture.png.isEmpty())
            layer.pictures.push_back(picture);
    }
    for (QJsonValue const& mv : lo["frameMarks"].toArray()) {
        QColor const colour(mv.toArray().at(1).toString());
        if (colour.isValid() && mv.toArray().at(0).toInt(-1) >= 0)
            layer.frameMarks.insert(mv.toArray().at(0).toInt(), colour);
    }
    for (QJsonValue const& kv : lo["keyExposures"].toArray())
        layer.keyExposures.push_back(kv.toInt());
    layer.symbolId = lo["symbol"].toInt(0);
    layer.syncGroup = std::max(0, lo["sync"].toInt(0));
    layer.hiddenSheets = lo["hiddenSheets"].toInt(0) & 15;
    layer.cloneGroup = std::max(0, lo["clone"].toInt(0));
    layer.cloneTiming = lo["cloneTiming"].toBool(true);
    layer.bitmap = lo["bitmap"].toBool(false);
    layer.bitmapArt = lo["bitmapArt"].toInt(0) & 11;
    layer.bendOnBones = lo["bendOnBones"].toBool(false);
    layer.jointSmoothness = std::clamp(lo["jointSmooth"].toDouble(0.0), 0.0, 1000.0);
    for (QJsonValue const& v : lo["influences"].toArray()) {
        QJsonObject const o = v.toObject();
        BoneInfluence z;
        z.type = std::clamp(o["type"].toInt(0), 0, 3);
        z.left = std::max(0.0, o["left"].toDouble(z.left));
        z.right = std::max(0.0, o["right"].toDouble(z.right));
        z.begin = std::max(0.0, o["begin"].toDouble(z.begin));
        z.end = std::max(0.0, o["end"].toDouble(z.end));
        z.symmetric = o["symmetric"].toBool(true);
        z.fade = std::max(0.0, o["fade"].toDouble(z.fade));
        z.exponent = std::clamp(o["exponent"].toDouble(1.0), 0.05, 20.0);
        z.fadeInside = o["fadeInside"].toBool(false);
        z.stiffness = std::clamp(o["stiffness"].toDouble(0.0), 0.0, 1.0);
        QJsonArray const points = o["shape"].toArray();
        for (int i = 0; i + 1 < points.size(); i += 2)
            z.shape.push_back(QPointF(points[i].toDouble(), points[i + 1].toDouble()));
        layer.influences.push_back(z);
    }
    if (lo.contains("chainScale")) {
        QJsonObject const c = lo["chainScale"].toObject();
        ChainScale& s = layer.chainScale;
        s.leftStart = c["ls"].toDouble(1.0);
        s.leftEnd = c["le"].toDouble(1.0);
        s.rightStart = c["rs"].toDouble(1.0);
        s.rightEnd = c["re"].toDouble(1.0);
        s.uniform = c["uniform"].toBool(false);
        s.waveLeft = c["wl"].toDouble(0.0);
        s.waveRight = c["wr"].toDouble(0.0);
        s.periodLeft = std::max(1.0, c["pl"].toDouble(100.0));
        s.periodRight = std::max(1.0, c["pr"].toDouble(100.0));
        s.offsetLeft = c["ol"].toDouble(0.0);
        s.offsetRight = c["or"].toDouble(0.0);
        s.waveSameAsLeft = c["same"].toBool(true);
        s.spanLeft = std::max(0.0, c["spl"].toDouble(0.0));
        s.spanRight = std::max(0.0, c["spr"].toDouble(0.0));
        s.fadeInLeft = std::max(0.0, c["fil"].toDouble(0.0));
        s.fadeOutLeft = std::max(0.0, c["fol"].toDouble(0.0));
        s.fadeInRight = std::max(0.0, c["fir"].toDouble(0.0));
        s.fadeOutRight = std::max(0.0, c["for"].toDouble(0.0));
        s.curved = c["curved"].toBool(false);
        s.leftStartHandlePos = std::clamp(c["lshp"].toDouble(1.0 / 3.0), 0.0, 1.0);
        s.leftStartHandleScale = c["lshs"].toDouble(1.0);
        s.leftEndHandlePos = std::clamp(c["lehp"].toDouble(2.0 / 3.0), 0.0, 1.0);
        s.leftEndHandleScale = c["lehs"].toDouble(1.0);
        s.rightStartHandlePos = std::clamp(c["rshp"].toDouble(1.0 / 3.0), 0.0, 1.0);
        s.rightStartHandleScale = c["rshs"].toDouble(1.0);
        s.rightEndHandlePos = std::clamp(c["rehp"].toDouble(2.0 / 3.0), 0.0, 1.0);
        s.rightEndHandleScale = c["rehs"].toDouble(1.0);
        s.offsetDeformerLeft = c["odl"].toDouble(0.0);
        s.offsetDeformerRight = c["odr"].toDouble(0.0);
        s.offsetScalingLeft = c["osl"].toDouble(0.0);
        s.offsetScalingRight = c["osr"].toDouble(0.0);
    }
    {
        QJsonArray const points = lo["trackers"].toArray();
        for (int i = 0; i + 1 < points.size() && layer.trackers.size() < 3; i += 2)
            layer.trackers.push_back(QPointF(points[i].toDouble(), points[i + 1].toDouble()));
        layer.trackerSampling = std::clamp(lo["trackerSampling"].toInt(0), 0, 3);
    }
    if (lo.contains("pointDeformer")) {
        QJsonObject const o = lo["pointDeformer"].toObject();
        PointDeformer& d = layer.pointDeformer;
        d.kind = std::clamp(o["kind"].toInt(0), 0, 4);
        d.cols = std::clamp(o["cols"].toInt(2), 1, 64);
        d.rows = std::clamp(o["rows"].toInt(2), 1, 64);
        QJsonArray const area = o["area"].toArray();
        if (area.size() == 4)
            d.area = QRectF(area[0].toDouble(), area[1].toDouble(), area[2].toDouble(), area[3].toDouble());
        QJsonArray const points = o["points"].toArray();
        for (int i = 0; i + 1 < points.size(); i += 2)
            d.points.push_back(QPointF(points[i].toDouble(), points[i + 1].toDouble()));
        for (QJsonValue const& g : o["groups"].toArray())
            d.groups.push_back(g.toInt());
        d.curveType = std::clamp(o["curveType"].toInt(1), 0, 2);
        d.minDistance = std::max(0.0, o["min"].toDouble(0.0));
        d.maxDistance = std::max(0.0, o["max"].toDouble(0.0));
        d.blendDistance = std::max(0.01, o["blend"].toDouble(50.0));
        d.preBlend = std::clamp(o["pre"].toDouble(2.0), 0.1, 20.0);
        d.postBlend = std::clamp(o["post"].toDouble(1.0), 0.0, 1.0);
        d.pointsToConsider = std::max(0, o["consider"].toInt(0));
        d.individual = o["individual"].toBool(true);
        if ((d.kind == PointDeformer::Lattice || d.kind == PointDeformer::Mesh) && d.points.size() != (d.cols + 1) * (d.rows + 1))
            d = PointDeformer();    // (a grid that does not add up is not kept)
    }
    if (lo.contains("constraint")) {
        QJsonObject const o = lo["constraint"].toObject();
        Constraint& c = layer.constraint;
        c.kind = std::clamp(o["kind"].toInt(0), 0, 6);
        for (QJsonValue const& v : o["anchors"].toArray())
            c.anchors.push_back(v.toInt());
        QJsonArray const rest = o["rest"].toArray();
        for (int i = 0; i + 1 < rest.size(); i += 2)
            c.rest.push_back(QPointF(rest[i].toDouble(), rest[i + 1].toDouble()));
        c.volume = o["volume"].toDouble(0.0);
        c.volumeMin = o["volumeMin"].toDouble(0.1);
        c.volumeMax = o["volumeMax"].toDouble(10.0);
        c.distanceMin = o["distanceMin"].toDouble(0.0);
        c.distanceMax = o["distanceMax"].toDouble(0.0);
        c.balance = std::clamp(o["balance"].toDouble(1.0), 0.0, 1.0);
        c.allowFlip = o["allowFlip"].toBool(true);
        c.flipX = o["flipX"].toBool(true);
        c.flipY = o["flipY"].toBool(true);
        c.skewType = std::clamp(o["skewType"].toInt(0), 0, 2);
        c.inertiaX = o["ix"].toDouble(0.6);
        c.inertiaY = o["iy"].toDouble(0.6);
        c.inertiaRotate = o["ir"].toDouble(0.6);
        c.inertiaScale = o["is"].toDouble(0.6);
        c.tensionX = o["tx"].toDouble(0.3);
        c.tensionY = o["ty"].toDouble(0.3);
        c.tensionRotate = o["tr"].toDouble(0.3);
        c.tensionScale = o["ts"].toDouble(0.3);
        c.staticX = o["sx"].toDouble(0.0);
        c.staticY = o["sy"].toDouble(0.0);
        c.staticAngle = o["sa"].toDouble(0.0);
        c.staticScaleX = o["ssx"].toDouble(1.0);
        c.staticScaleY = o["ssy"].toDouble(1.0);
        c.staticSkew = o["ssk"].toDouble(0.0);
        c.fromGrandparent = o["grand"].toBool(false);
        c.limitTranslate = o["lt"].toBool(true);
        c.limitRotate = o["lr"].toBool(true);
        c.limitScale = o["ls"].toBool(true);
        c.limitSkew = o["lk"].toBool(true);
        c.invert = o["invert"].toBool(false);
        c.inertiaSkew = o["iskew"].toDouble(0.6);
        c.tensionSkew = o["tskew"].toDouble(0.3);
        c.skewModifier = o["skewMod"].toDouble(1.0);
        c.matchSwitch = o["match"].toBool(false);
        c.staticSkewY = o["sskY"].toDouble(0.0);
        c.staticUniform = o["uniform"].toBool(false);
    }
    if (QJsonArray const loop = lo["loop"].toArray(); loop.size() == 3) {
        layer.loopType = std::clamp(loop[0].toInt(0), 0, 2);
        layer.loopStart = loop[1].toInt(-1);
        layer.loopEnd = loop[2].toInt(-1);
    }
    layer.shapeAware = lo["shapeAware"].toBool(false);
    layer.overlayRigidity = lo["overlayRigidity"].toBool(false);
    layer.warpCurve = std::clamp(lo["warpCurve"].toInt(0), 0, 2);
    layer.warpIntervals = std::clamp(lo["warpIntervals"].toInt(12), 1, 200);
    if (QJsonArray const m = lo["muscle"].toArray(); m.size() == 3) {
        layer.muscleLeft = m[0].toDouble();
        layer.muscleRight = m[1].toDouble();
        layer.muscleSpan = std::max(1.0, m[2].toDouble(40.0));
    }
    if (QJsonArray const f = lo["fold"].toArray(); f.size() == 2) {
        layer.fold = std::clamp(f[0].toInt(0), 0, 2);
        layer.foldAngle = std::clamp(f[1].toDouble(45.0), 0.0, 180.0);
    }
    layer.lineDeformQuality = std::clamp(lo["lineDeformQuality"].toInt(1), 0, 3);
    layer.linePreserveThickness = lo["linePreserveThickness"].toBool(true);
    layer.lineDeformSmooth = std::clamp(lo["lineDeformSmooth"].toInt(0), 0, 10);
    layer.lineDeformFitError = std::clamp(lo["lineDeformFitError"].toDouble(0.0), 0.0, 50.0);
    layer.hiddenFunctions = lo["hiddenFunctions"].toInt(0) & 511;
    for (QJsonValue const& lv : lo["links"].toArray()) {
        QJsonArray const link = lv.toArray();
        int const value = link.at(0).toInt(-1), function = link.at(1).toInt(0);
        if (value >= 0 && value < Driver::ValueCount && function > 0 && layer.linkOf(value) == 0)
            layer.links.push_back({value, function});
    }
    for (QJsonValue const& dv : lo["drivers"].toArray()) {
        QJsonObject const d = dv.toObject();
        Driver driver;
        driver.value = d["value"].toInt(-1);
        driver.source = d["source"].toInt(0);
        driver.sourceValue = d["sourceValue"].toInt(-1);
        driver.factor = d["factor"].toDouble(1.0);
        driver.offset = d["offset"].toDouble(0.0);
        if (driver.value >= 0 && driver.value < Driver::ValueCount && driver.sourceValue >= 0 && driver.sourceValue < Driver::ValueCount)
            layer.drivers.push_back(driver);
    }
    for (QJsonValue const& dv : lo["skin"].toArray()) {
        QJsonArray const d = dv.toArray();
        if (d.size() != 5 || d[0].toInt(-1) < 0 || d[3].toDouble() <= 0.0)
            continue;
        layer.skin.push_back({d[0].toInt(), QPointF(d[1].toDouble(), d[2].toDouble()), d[3].toDouble(), std::clamp(d[4].toDouble(), -1.0, 1.0)});
    }
    {
        // (A mode of a newer version: laid over as usual.)
        static char const* const kBlends[Layer::BlendCount] = {"normal", "multiply", "screen", "overlay", "darken", "lighten", "colourDodge",
                                                               "colourBurn", "hardLight", "softLight", "difference", "exclusion", "add"};
        QString const blend = lo["blend"].toString();
        for (int b = 0; b < Layer::BlendCount; ++b)
            if (blend == QLatin1String(kBlends[b]))
                layer.blend = b;
    }
    layer.bitmapResolution = std::clamp(lo["bitmapResolution"].toInt(100), 25, 400);
    layer.ikExcluded = lo["ikExcluded"].toBool(false);
    layer.ikNail = lo["ikNail"].toBool(false);
    layer.ikTranslateTop = lo["ikTranslateTop"].toBool(false);
    layer.ikHoldX = lo["ikHoldX"].toBool(false);
    layer.ikHoldY = lo["ikHoldY"].toBool(false);
    layer.ikCanRotate = lo["ikCanRotate"].toBool(true);
    layer.ikStiffness = std::clamp(lo["ikStiffness"].toDouble(0.0), 0.0, 1.0);
    layer.ikHoldAngle = lo["ikHoldAngle"].toBool(false);
    if (QJsonArray const limits = lo["ikLimits"].toArray(); limits.size() == 2) {
        layer.ikLimited = true;
        layer.ikMin = std::min(limits[0].toDouble(), limits[1].toDouble());
        layer.ikMax = std::max(limits[0].toDouble(), limits[1].toDouble());
    }
    layer.collapsed = lo["collapsed"].toBool(false);
    if (QString const track = lo["track"].toString(); !track.isEmpty())
        layer.trackColor = QColor(track);
    layer.opacity = std::clamp(lo["opacity"].toDouble(1.0), 0.0, 1.0);
    for (QJsonValue const& dv : lo["drawings"].toArray())
        layer.drawings.push_back(drawingFromJson(dv, folder, images));
    for (QJsonValue const& cv : lo["cells"].toArray()) {
        int const c = cv.toInt(Layer::kNoDrawing);
        layer.cells.push_back(c >= 0 && c < layer.drawings.size() ? c : Layer::kNoDrawing);
    }
    layer.cells.resize(frameCount, Layer::kNoDrawing);
    layer.tidyKeyExposures();

    // Version 3: pegs, parents and keyframes.  Older files have none of it.
    layer.id = lo["id"].toInt(0);
    QString const kind = lo["kind"].toString();
    layer.kind = kind == QLatin1String("peg") ? Layer::Peg : kind == QLatin1String("camera") ? Layer::Camera
                 : kind == QLatin1String("sound") ? Layer::Sound : kind == QLatin1String("card") ? Layer::ColourCard
                 : kind == QLatin1String("group") ? Layer::Group : kind == QLatin1String("bone") ? Layer::Bone
                 : kind == QLatin1String("quadmap") ? Layer::Quadmap : kind == QLatin1String("annotation") ? Layer::Annotation : Layer::DrawingLayer;
    if (QString const card = lo["cardColor"].toString(); !card.isEmpty())
        layer.cardColor = QColor(card);
    layer.boneLength = std::max(1.0, lo["boneLength"].toDouble(200.0));
    layer.fov = std::clamp(lo["fov"].toDouble(Layer::kDefaultFov), Layer::kMinFov, Layer::kMaxFov);
    layer.nearPlane = std::max(0.0, lo["nearPlane"].toDouble());
    layer.cameraAvailable = lo["cameraAvailable"].toBool(true);
    layer.farPlane = std::max(0.0, lo["farPlane"].toDouble());
    if (layer.farPlane > 0.0 && layer.farPlane <= layer.nearPlane)
        layer.farPlane = 0.0;
    QJsonArray const quad = lo["quad"].toArray();
    for (int i = 0; i + 1 < quad.size(); i += 2)
        layer.quad.push_back(QPointF(quad[i].toDouble(), quad[i + 1].toDouble()));
    QJsonArray const quadSize = lo["quadSize"].toArray();
    if (quadSize.size() == 2)
        layer.quadSize = QSizeF(quadSize[0].toDouble(), quadSize[1].toDouble());
    layer.soundFile = found(folder, lo["soundFile"].toString(), lo["soundRelative"].toString());
    QJsonArray const warp = lo["warp"].toArray();
    for (int i = 0; i + 1 < warp.size(); i += 2)
        layer.warp.push_back(QPointF(warp[i].toDouble(), warp[i + 1].toDouble()));
    layer.warp.resize(layer.warp.size() / 3 * 3);
    layer.warpClosed = lo["warpClosed"].toBool(false);
    QJsonArray const bones = lo["bones"].toArray();
    for (int i = 0; i + 1 < bones.size(); i += 2)
        layer.bones.push_back(QPointF(bones[i].toDouble(), bones[i + 1].toDouble()));
    layer.soundStart = lo["soundStart"].toInt(0);
    for (QJsonValue const& frame : lo["soundFrames"].toArray())
        layer.soundFrames << std::max(-1, frame.toInt(-1));
    for (QJsonValue const& cv : lo["soundClips"].toArray()) {
        QJsonObject const co = cv.toObject();
        SoundClip clip;
        clip.file = found(folder, co["file"].toString(), co["relative"].toString());
        clip.start = co["start"].toInt(0);
        clip.stop = co["stop"].toInt(-1);
        clip.offset = std::max(0.0, co["offset"].toDouble(0.0));
        clip.length = co["length"].toDouble(-1.0);
        clip.loops = std::max(1, co["loops"].toInt(1));
        clip.volume = std::clamp(co["volume"].toDouble(1.0), 0.0, 16.0);
        QJsonArray const envelope = co["envelope"].toArray();
        for (int i = 0; i + 1 < envelope.size(); i += 2)
            clip.envelope.push_back(QPointF(envelope[i].toDouble(), std::clamp(envelope[i + 1].toDouble(), 0.0, 16.0)));
        layer.soundClips.push_back(clip);
    }
    layer.soundVolume = std::clamp(lo["soundVolume"].toDouble(1.0), 0.0, 16.0);
    for (QJsonValue const& ev : lo["soundEffects"].toArray()) {
        QJsonObject const eo = ev.toObject();
        SoundEffect effect = SoundEffect::make(std::clamp(eo["type"].toInt(0), 0, SoundEffect::TypeCount - 1));
        effect.enabled = eo["enabled"].toBool(true);
        effect.a = eo["a"].toDouble(effect.a);
        effect.b = eo["b"].toDouble(effect.b);
        effect.c = eo["c"].toDouble(effect.c);
        layer.soundEffects.push_back(effect);
    }
    for (QChar const shape : lo["lipsync"].toString())
        layer.lipsync += QStringLiteral("ABCDEFGX").contains(shape) ? shape : QLatin1Char('X');
    layer.parent = lo["parent"].toInt(0);
    layer.parentBone = lo["parentBone"].toInt(-1);
    for (QJsonValue const& ev : lo["effects"].toArray()) {
        Effect e;
        if (effectFromJson(ev.toObject(), e))
            layer.effects.push_back(e);
    }
    QJsonArray const node = lo["node"].toArray();
    layer.nodePlaced = node.size() == 2;
    if (layer.nodePlaced)
        layer.nodePos = QPointF(node[0].toDouble(), node[1].toDouble());
    layer.nodeThumb = std::clamp(lo["nodeThumb"].toInt(0), 0, 2000);
    for (QJsonValue const& cv : lo["customAttributes"].toArray()) {
        QJsonObject const co = cv.toObject();
        if (!co["name"].toString().trimmed().isEmpty())
            layer.customAttributes.push_back({co["name"].toString().trimmed(), co["value"].toDouble(), co["function"].toInt(0)});
    }
    for (QJsonValue const& pv : lo["published"].toArray())
        if (QJsonArray const p = pv.toArray(); p.size() == 2)
            layer.published.push_back({p[0].toInt(), std::clamp(p[1].toInt(), 0, int(Driver::ValueCount) - 1)});
    layer.enable3d = lo["enable3d"].toBool(true);
    layer.alignment = std::clamp(lo["alignment"].toInt(0), 0, 3);
    layer.turnBeforeAlignment = lo["turnBeforeAlignment"].toBool(false);
    layer.flipHorizontal = lo["flipHorizontal"].toBool(false);
    layer.lineMultiply = lo["lineMultiply"].toDouble(1.0);
    layer.lineAdd = lo["lineAdd"].toDouble(0.0);
    layer.lineMin = lo["lineMin"].toDouble(0.0);
    layer.lineMax = lo["lineMax"].toDouble(0.0);
    layer.lineZoomIndependent = lo["lineZoomIndependent"].toBool(false);
    layer.readColour = lo["readColour"].toBool(true);
    layer.tileHorizontal = lo["tileHorizontal"].toBool(false);
    layer.tileVertical = lo["tileVertical"].toBool(false);
    layer.bitmapMultiplier = std::clamp(lo["bitmapMultiplier"].toDouble(1.0), 0.0, 1.0);
    layer.flipVertical = lo["flipVertical"].toBool(false);
    if (QJsonArray const clip = lo["clip"].toArray(); clip.size() == 2) {
        layer.clipping = true;
        layer.clipX = std::clamp(clip[0].toDouble(1.0), 0.01, 100.0);
        layer.clipY = std::clamp(clip[1].toDouble(1.0), 0.01, 100.0);
    }
    layer.antialiasing = std::clamp(lo["antialiasing"].toInt(Layer::AntialiasHigh), 0, int(Layer::AntialiasVeryHigh));
    layer.antialiasExponent = std::clamp(lo["antialiasExponent"].toDouble(1.0), 0.1, 10.0);
    layer.textureFilter = std::clamp(lo["textureFilter"].toInt(Layer::FilterSmooth), 0, int(Layer::FilterNearest));
    layer.colourSpace = lo["colourSpace"].toString();
    QJsonArray const pivot = lo["pivot"].toArray();
    layer.pivot = pivot.size() == 2 ? QPointF(pivot[0].toDouble(), pivot[1].toDouble())
                                    : QPointF(width / 2.0, height / 2.0);
    // A scale of nothing could not be undone with the transform tool.
    auto scale = [](double v) { return std::abs(v) < 0.001 ? (v < 0 ? -0.001 : 0.001) : v; };
    for (QJsonValue const& mv : lo["morphs"].toArray()) {
        QJsonArray const values = mv.toArray();
        Morph morph;
        morph.from = values.at(0).toInt(-1);
        morph.easeIn = std::clamp(values.at(1).toDouble(0.0), 0.0, 1.0);
        morph.easeOut = std::clamp(values.at(2).toDouble(0.0), 0.0, 1.0);
        for (QJsonValue const& hv : values.at(3).toArray()) {
            QJsonArray const hint = hv.toArray();
            if (hint.size() == 4)
                morph.hints.push_back(QLineF(hint[0].toDouble(), hint[1].toDouble(), hint[2].toDouble(), hint[3].toDouble()));
        }
        for (QJsonValue const& vv : values.at(4).toArray()) {
            QJsonArray const point = vv.toArray();
            double const time = point.at(0).toDouble(-1.0);
            if (point.size() == 2 && time > 0.0 && time < 1.0 && (morph.velocity.isEmpty() || time > morph.velocity.last().x()))
                morph.velocity.push_back(QPointF(time, std::clamp(point.at(1).toDouble(), -0.5, 1.5)));
        }
        for (QJsonValue const& gv : values.at(5).toArray()) {
            QJsonArray const group = gv.toArray();
            Morph::Group g;
            g.name = group.at(0).toString();
            for (QJsonValue const& k : group.at(1).toArray())
                g.first.push_back(k.toInt());
            for (QJsonValue const& k : group.at(2).toArray())
                g.second.push_back(k.toInt());
            QJsonObject const timing = group.at(3).toObject();
            g.start = std::clamp(timing["start"].toDouble(0.0), 0.0, 1.0);
            g.stop = std::clamp(timing["stop"].toDouble(1.0), 0.0, 1.0);
            g.path = timing["path"].toInt(-1);
            morph.groups.push_back(g);
        }
        QJsonObject const extra = values.at(6).toObject();
        for (QJsonValue const& tv : extra["hintTypes"].toArray())
            morph.hintTypes.push_back(std::clamp(tv.toInt(), int(Morph::Contour), int(Morph::Vanishing)));
        morph.quality = std::clamp(extra["quality"].toDouble(0.2), 0.0, 1.0);
        morph.flatten = extra["flatten"].toBool(false);
        for (QJsonValue const& pv : extra["paths"].toArray()) {
            QJsonObject const po = pv.toObject();
            Morph::Path path;
            path.name = po["name"].toString();
            for (QJsonValue const& xy : po["points"].toArray())
                path.points << QPointF(xy.toArray().at(0).toDouble(), xy.toArray().at(1).toDouble());
            path.used = po["used"].toBool(true);
            path.translation = po["translation"].toBool(true);
            path.rotation = po["rotation"].toBool(false);
            morph.paths.push_back(path);
        }
        for (Morph::Group& g : morph.groups)
            if (g.path >= morph.paths.size())
                g.path = -1;
        if (morph.from >= 0)
            layer.morphs.push_back(morph);
    }
    keysFromJson(lo["keys"].toArray(), layer, frameCount);
    if (!layer.holdsDrawings()) {
        layer.drawings.clear();
        layer.cells.fill(Layer::kNoDrawing);
    }
    return layer;
}

void keysFromJson(QJsonArray const& array, Layer& layer, int frameCount, bool extended)
{
    auto scale = [](double v) { return std::abs(v) < 0.001 ? (v < 0 ? -0.001 : 0.001) : v; };
    for (QJsonValue const& kv : array) {
        QJsonObject const ko = kv.toObject();
        int const frame = ko["frame"].toInt(-1);
        if (!ko["frame"].isDouble() || (!extended && (frame < 0 || frame >= frameCount)))
            continue;
        Pose pose;
        pose.x = ko["x"].toDouble();
        pose.y = ko["y"].toDouble();
        pose.scaleX = scale(ko["sx"].toDouble(1.0));
        pose.scaleY = scale(ko["sy"].toDouble(1.0));
        pose.rotation = ko["rot"].toDouble();
        pose.skew = ko["skew"].toDouble(0.0);
        pose.z = ko["z"].toDouble(0.0);
        pose.rotX = ko["rx"].toDouble(0.0);
        pose.rotY = ko["ry"].toDouble(0.0);
        pose.fov = ko["fov"].toDouble(0.0) > 0.0 ? std::clamp(ko["fov"].toDouble(), Layer::kMinFov, Layer::kMaxFov) : 0.0;
        pose.opacity = std::clamp(ko["op"].toDouble(1.0), 0.0, 1.0);
        for (QJsonValue const& v : ko["fx"].toArray())
            pose.fx.push_back(std::max(0.0, v.toDouble()));
        for (QJsonValue const& b : ko["bend"].toArray())
            pose.bend.push_back(b.toDouble());
        pose.deform = std::clamp(ko["deform"].toDouble(1.0), 0.0, 1.0);
        pose.constraint = ko["constraint"].toDouble(1.0);
        {
            QJsonArray const handles = ko["handles"].toArray();
            for (int i = 0; i + 1 < handles.size(); i += 2)
                pose.handles.push_back(QPointF(handles[i].toDouble(), handles[i + 1].toDouble()));
        }
        {
            QJsonArray const pulled = ko["quad"].toArray();
            for (int i = 0; i + 1 < pulled.size() && i < 8; i += 2)
                pose.quad.push_back(QPointF(pulled[i].toDouble(), pulled[i + 1].toDouble()));
            QJsonArray const moved = ko["warp"].toArray();
            for (int i = 0; i + 1 < moved.size(); i += 2)
                pose.warp.push_back(QPointF(moved[i].toDouble(), moved[i + 1].toDouble()));
        }
        for (QJsonValue const& pv : ko["points"].toArray()) {
            QJsonArray const v = pv.toArray();
            if (v.size() < 11)
                continue;
            PointMove m;
            m.drawing = v[0].toInt();
            m.sheet = std::clamp(v[1].toInt(), 0, int(Drawing::SheetCount) - 1);
            m.fill = v[2].toInt(-1);
            m.line = v[3].toInt();
            m.point = v[4].toInt();
            m.by = QPointF(v[5].toDouble(), v[6].toDouble());
            m.in = QPointF(v[7].toDouble(), v[8].toDouble());
            m.out = QPointF(v[9].toDouble(), v[10].toDouble());
            pose.points.push_back(m);
        }
        std::sort(pose.points.begin(), pose.points.end(), [](PointMove const& a, PointMove const& b) { return a.comesBefore(b); });
        layer.setKey(frame, pose);
        Keyframe& key = layer.keys[layer.keyIndex(frame)];
        key.tween = ko["tween"].toBool(true);
        key.parts = ko["parts"].toInt(Keyframe::AllParts) & Keyframe::AllParts;
        if (key.parts == 0)
            key.parts = Keyframe::AllParts;
        key.easeIn = std::clamp(ko["ein"].toDouble(0.0), 0.0, 1.0);
        key.easeOut = std::clamp(ko["eout"].toDouble(0.0), 0.0, 1.0);
        key.liftIn = std::clamp(ko["lin"].toDouble(0.0), -2.0, 2.0);
        key.liftOut = std::clamp(ko["lout"].toDouble(0.0), -2.0, 2.0);
        for (QJsonValue const& cv : ko["curves"].toArray()) {
            QJsonArray const c = cv.toArray();
            if (c.size() < 7 || c[0].toInt(-1) < 0 || c[0].toInt() >= Driver::ValueCount)
                continue;
            ValueCurve curve;
            curve.value = c[0].toInt();
            curve.in = QPointF(std::min(0.0, c[1].toDouble()), c[2].toDouble());
            curve.out = QPointF(std::max(0.0, c[3].toDouble()), c[4].toDouble());
            curve.corner = c[5].toBool();
            curve.after = std::clamp(c[6].toInt(), 0, int(ValueCurve::Held));
            key.setCurve(curve);
        }
        QJsonArray const controls = ko["controls"].toArray();
        for (int i = 0; i + 1 < controls.size(); i += 2)
            key.controls.push_back(QPointF(controls[i].toDouble(), controls[i + 1].toDouble()));
        for (QJsonValue const z : ko["controlsZ"].toArray())
            if (key.controlsZ.size() < key.controls.size())
                key.controlsZ.push_back(z.toDouble());
        QJsonArray const tcb = ko["tcb"].toArray();
        if (tcb.size() == 3) {
            key.tension = std::clamp(tcb[0].toDouble(), -1.0, 1.0);
            key.continuity = std::clamp(tcb[1].toDouble(), -1.0, 1.0);
            key.bias = std::clamp(tcb[2].toDouble(), -1.0, 1.0);
        } else {
            key.tension = key.continuity = key.bias = 0.0;     // (not the defaults for new keyframes)
        }
    }
}

}  // namespace scene_read

QImage readPictureFile(QString const& file, bool ownProfile, int sourceFrame)
{
    QImage image = ImageFiles::load(file,nullptr,sourceFrame);
    if (ownProfile && !image.isNull() && image.colorSpace().isValid() && image.colorSpace() != QColorSpace(QColorSpace::SRgb))
        image.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return image;
}
