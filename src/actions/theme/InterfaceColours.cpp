#include "actions/theme/InterfaceColours.h"

#include <QHash>
#include <QSettings>

namespace InterfaceColours {

QList<Entry> const& entries()
{
    static QList<Entry> const all = {
        {"canvasGrid", "Views", "Grid", QColor(30, 30, 30, 190)},
        {"planningCamera", "Scene Planning", "Camera Cone", QColor(111, 168, 232)},
        {"planningBorder", "Scene Planning", "Border Colour", QColor(30, 30, 30)},
        {"planningSelection", "Scene Planning", "Selection Shading", QColor(255, 190, 70, 70)},
        {"brushPreview", "Views", "Brush Preview Background", QColor(228, 228, 226)},
        {"smoothBrush", "Views", "Smoothing Tool Brush", QColor(255, 150, 40, 80)},
        {"transformTool", "Camera", "Transform Tool", QColor(255, 170, 40)},
        {"pegAnimateRange", "Camera", "Peg: Animate Onion Skin Range", QColor(120, 200, 255)},
        {"pegAnimateOff", "Camera", "Peg: Animate Off", QColor(170, 170, 170)},
        {"transformHandle", "Camera", "Handle", QColor(255, 255, 255)},
        {"pivotLight", "Camera", "Light Pivot", QColor(255, 170, 40)},
        {"pivotDark", "Camera", "Dark Pivot", QColor(20, 20, 20)},
        {"pegPivotLight", "Camera", "Light Peg Pivot", QColor(120, 220, 120)},
        {"pegPivotDark", "Camera", "Dark Peg Pivot", QColor(20, 20, 20)},
        {"cameraKeyframe", "Camera", "Keyframe", QColor(120, 200, 255)},
        {"controlPoint", "Camera", "Control Point", QColor(255, 190, 70)},
        {"rotationControl1", "Camera", "Rotation Control 1", QColor(240, 90, 90)},
        {"rotationControl2", "Camera", "Rotation Control 2", QColor(255, 200, 80)},
        {"scaleControl", "Camera", "Scale Control", QColor(90, 170, 250)},
        {"skewControl", "Camera", "Skew Control", QColor(170, 120, 240)},
        {"cameraDrawingLabel", "Camera", "Drawing Tool Label", QColor(255, 128, 48)},
        {"cameraWireframe", "Camera", "Deformation Mesh Wireframe", QColor(90, 220, 140)},
        {"cameraSpline", "Camera", "Spline", QColor(120, 200, 255)},
        {"cameraHighlight", "Camera", "Highlighting", QColor(235, 45, 180)},
        {"layerPropertiesMotionKey", "Layer Properties", "Motion Keyframe", QColor(255, 190, 70)},
        {"layerPropertiesStopKey", "Layer Properties", "Stop-Motion Keyframe", QColor(120, 200, 255)},
        {"timelineBackground", "Timeline", "Background", QColor(27, 28, 34), QColor(226, 226, 226)},
        {"timelineCurrentLayer", "Timeline", "Current Layer", QColor(50, 62, 76), QColor(176, 212, 219)},
        {"timelineExposed", "Timeline", "Exposed Cell", QColor(84, 100, 122), QColor(172, 172, 172)},
        {"timelineCurrentFrame", "Timeline", "Current Frame", QColor(224, 36, 36), QColor(204, 44, 32)},
        {"timelineKeyframe", "Timeline", "Motion Keyframe", QColor(255, 190, 70)},
        {"timelineStopKeyframe", "Timeline", "Stop-Motion Keyframe", QColor(255, 190, 70)},
        {"timelineKeyMark", "Timeline", "Key Drawing Mark", QColor(232, 76, 61)},
        {"timelineBreakdownMark", "Timeline", "Breakdown Drawing Mark", QColor(80, 150, 240)},
        {"timelineInBetweenMark", "Timeline", "In-between Drawing Mark", QColor(90, 200, 110)},
        {"timelineOnionSkin", "Timeline", "Onion Skin Range", QColor(70, 150, 235)},
        {"timelineSelection", "Timeline", "Selection", QColor(42, 155, 176, 95), QColor(25, 109, 125, 80)},
        {"timelineTempoBeat", "Timeline", "Tempo Beat Line", QColor(150, 150, 160)},
        {"timelineTempoBar", "Timeline", "Tempo Bar Line", QColor(230, 190, 90)},
        {"xsheetBackground", "Exposure Sheet", "Background", QColor(27, 28, 34), QColor(226, 226, 226)},
        {"xsheetPaper", "Exposure Sheet", "Cells", QColor(44, 47, 56), QColor(240, 240, 240)},
        {"xsheetExposed", "Exposure Sheet", "Exposed Cell", QColor(84, 100, 122), QColor(198, 198, 198)},
        {"xsheetCurrentFrame", "Exposure Sheet", "Current Frame", QColor(224, 36, 36), QColor(204, 44, 32)},
        {"xsheetKeyframe", "Exposure Sheet", "Keyframe", QColor(255, 190, 70)},
        {"xsheetCurrentDrawing", "Exposure Sheet", "Current Drawing", QColor(235, 205, 95, 150)},
        {"xsheetLightTable", "Exposure Sheet", "Light Table", QColor(250, 236, 190)},
        {"xsheetOnionSkin", "Exposure Sheet", "Onion Skin", QColor(70, 150, 235)},
        {"xsheetFrameBeat", "Exposure Sheet", "Frame per Beat", QColor(140, 140, 140)},
        {"xsheetBeatBar", "Exposure Sheet", "Beat per Bar", QColor(225, 225, 225)},
        {"xsheetDrawingColumn", "Exposure Sheet", "Drawing Columns", QColor(72, 104, 150)},
        {"xsheetTimingColumn", "Exposure Sheet", "Timing Columns", QColor(104, 128, 76)},
        {"xsheetExpressionColumn", "Exposure Sheet", "Expression Columns", QColor(150, 84, 130)},
        {"xsheetFunctionColumn", "Exposure Sheet", "Function Columns", QColor(170, 124, 44)},
        {"xsheetAnnotationColumn", "Exposure Sheet", "Annotation Columns", QColor(226, 222, 204)},
        {"xsheetSoundColumn", "Exposure Sheet", "Sound Column Colour", QColor(52,120,84)},
        {"nodeBackground", "Node View", "Background", QColor(27, 28, 34)},
        {"nodeLight", "Node View", "Node Light Colour", QColor(96, 98, 104)},
        {"nodeDark", "Node View", "Node Dark Colour", QColor(20, 21, 23)},
        {"nodeEditorLight", "Node View", "Node Editor Button Light Colour", QColor(210, 212, 216)},
        {"nodeEditorDark", "Node View", "Node Editor Button Dark Colour", QColor(40, 42, 46)},
        {"nodeDrawing", "Node View", "Drawing Nodes", QColor(72, 92, 128)},
        {"nodePeg", "Node View", "Move Nodes Light Colour", QColor(150, 108, 30)},
        {"nodePegDark", "Node View", "Move Nodes Dark Colour", QColor(20, 21, 23)},
        {"nodeCamera", "Node View", "Camera Nodes Background", QColor(60, 96, 140)},
        {"nodeCameraBorder", "Node View", "Camera Nodes Border", QColor(20, 21, 23)},
        {"nodeSound", "Node View", "Sound Nodes", QColor(52, 120, 84)},
        {"nodeGroup", "Node View", "Group Light Colour", QColor(40, 118, 122)},
        {"nodeGroupDark", "Node View", "Group Dark Colour", QColor(20, 21, 23)},
        {"nodeGroupEffect", "Node View", "Node Group Effect Light Colour", QColor(110, 70, 120)},
        {"nodeGroupEffectDark", "Node View", "Node Group Effect Dark Colour", QColor(20, 21, 23)},
        {"nodeEffect", "Node View", "Effect Nodes", QColor(128, 70, 110)},
        {"nodeComposite", "Node View", "Composite Nodes", QColor(96, 76, 128)},
        {"nodeNoFlatten", "Node View", "Composite Nodes Light Colour When Not Flattening the Output", QColor(128, 96, 150)},
        {"nodeNoFlattenDark", "Node View", "Composite Nodes Dark Colour When Not Flattening the Output", QColor(240, 200, 90)},
        {"nodeDisplay", "Node View", "I/O Nodes Light Colour", QColor(70, 72, 78)},
        {"nodeDisplayDark", "Node View", "I/O Nodes Dark Colour", QColor(20, 21, 23)},
        {"nodeProxyPort", "Node View", "Proxy Port Light Colour", QColor(52, 96, 100)},
        {"nodeProxyPortDark", "Node View", "Proxy Port Dark Colour", QColor(20, 21, 23)},
        {"nodePortImage", "Node View", "Image Port Light Colour", QColor(210, 212, 216)},
        {"nodePortImageDark", "Node View", "Image Port Dark Colour", QColor(20, 21, 23)},
        {"nodePortPeg", "Node View", "Peg Port Light Colour", QColor(255, 190, 70)},
        {"nodePortPegDark", "Node View", "Peg Port Dark Colour", QColor(20, 21, 23)},
        {"nodePegCable", "Node View", "Peg Cable", QColor(255, 190, 70)},
        {"nodeImageCable", "Node View", "Image Cable", QColor(111, 168, 232)},
        {"nodeWideCableInner", "Node View", "Wide Cable Inner Line", QColor(240, 200, 90)},
        {"nodeThumbnailBackground", "Node View", "Default Thumbnail Background", QColor(255, 255, 255)},
        {"libraryThumbnailBackground", "Views", "Library Thumbnail Background", QColor(23, 24, 29), QColor(240, 240, 240)},
        {"nodeSelected", "Node View", "Element Selected", QColor(255, 255, 255)},
        {"nodeShadow", "Node View", "Node Shadow", QColor(0, 0, 0, 90)},
        {"backdropInnerStroke", "Backdrops", "Inner Stroke", QColor(0, 0, 0, 90)},
        {"backdropResize", "Backdrops", "Resize Grip", QColor(235, 235, 235)},
        {"backdrop0", "Backdrops", "Colour 1", QColor(70, 110, 160)},
        {"backdrop1", "Backdrops", "Colour 2", QColor(60, 140, 120)},
        {"backdrop2", "Backdrops", "Colour 3", QColor(90, 150, 70)},
        {"backdrop3", "Backdrops", "Colour 4", QColor(160, 150, 60)},
        {"backdrop4", "Backdrops", "Colour 5", QColor(180, 120, 50)},
        {"backdrop5", "Backdrops", "Colour 6", QColor(170, 80, 60)},
        {"backdrop6", "Backdrops", "Colour 7", QColor(160, 60, 100)},
        {"backdrop7", "Backdrops", "Colour 8", QColor(120, 70, 150)},
        {"backdrop8", "Backdrops", "Colour 9", QColor(80, 80, 160)},
        {"backdrop9", "Backdrops", "Colour 10", QColor(50, 120, 170)},
        {"backdrop10", "Backdrops", "Colour 11", QColor(100, 100, 100)},
        {"backdrop11", "Backdrops", "Colour 12", QColor(140, 140, 140)},
        {"backdrop12", "Backdrops", "Colour 13", QColor(120, 90, 60)},
        {"backdrop13", "Backdrops", "Colour 14", QColor(60, 90, 70)},
        {"backdrop14", "Backdrops", "Colour 15", QColor(200, 170, 110)},
        {"backdrop15", "Backdrops", "Colour 16", QColor(110, 160, 190)},
        {"backdrop16", "Backdrops", "Colour 17", QColor(190, 110, 140)},
        {"functionBackground", "Function Editors", "Background", QColor(34, 36, 42), QColor(220, 220, 220)},
        {"functionPlot", "Function Editors", "Graph", QColor(23, 24, 29), QColor(246, 246, 246)},
        {"functionGrid", "Function Editors", "Grid", QColor(43, 46, 55), QColor(214, 214, 214)},
        {"functionForeground", "Function Editors", "Foreground Curve", QColor(235, 200, 90)},
        {"functionAxis", "Function Editors", "Zero Line", QColor(92, 99, 114), QColor(140, 140, 140)},
        {"functionCurrentFrame", "Function Editors", "Current Frame", QColor(224, 36, 36), QColor(204, 44, 32)},
        {"functionCurveX", "Function Editors", "X Curve", QColor(232, 96, 84)},
        {"functionCurveY", "Function Editors", "Y Curve", QColor(110, 200, 120)},
        {"functionCurveZ", "Function Editors", "Z Curve", QColor(90, 210, 200)},
        {"functionBgCurve", "Function Editors", "Background Curve Colour", QColor(150, 150, 150)},
        {"functionBgCurveX", "Function Editors", "Background X Curve Colour", QColor(150, 90, 84)},
        {"functionBgCurveY", "Function Editors", "Background Y Curve Colour", QColor(90, 140, 96)},
        {"functionBgCurveZ", "Function Editors", "Background Z Curve Colour", QColor(80, 140, 136)},
        {"functionSelected", "Function Editors", "Point Selected", QColor(235, 60, 60)},
        {"xsheetBezierColumn", "Exposure Sheet", "Bezier Column Colour", QColor(214, 120, 70)},
        {"xsheetEaseColumn", "Exposure Sheet", "Ease Column Colour", QColor(120, 190, 110)},
        {"xsheetVeloColumn", "Exposure Sheet", "Velobased Column Colour", QColor(200, 110, 200)},
        {"xsheetPathColumn", "Exposure Sheet", "3D Path Column Colour", QColor(90, 180, 220)},
        {"functionColumn", "Function Editors", "Function Column Curve", QColor(240, 200, 90)},
        {"functionHandle", "Function Editors", "Handles", QColor(240, 210, 70)},
    };
    return all;
}

static bool s_light = false;

QColor const& Entry::inUse() const
{
    return s_light && light.isValid() ? light : usual;
}

static void fill(QHash<QString, QColor>& colours)
{
    QSettings const s(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
    for (Entry const& e : entries()) {
        QColor const own(s.value(QStringLiteral("prefs/colours/") + QLatin1String(e.key)).toString());
        colours.insert(QLatin1String(e.key), own.isValid() ? own : e.inUse());
    }
}

static QHash<QString, QColor>& cache()
{
    static QHash<QString, QColor> colours = [] {
        QHash<QString, QColor> read;
        fill(read);
        return read;
    }();
    return colours;
}

QColor get(char const* key)
{
    return cache().value(QLatin1String(key), QColor(255, 0, 255));
}

void set(QString const& key, QColor const& colour)
{
    QSettings s(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
    if (colour.isValid())
        s.setValue(QStringLiteral("prefs/colours/") + key, colour.name(QColor::HexArgb));
    else
        s.remove(QStringLiteral("prefs/colours/") + key);
    // (Only this one: the preferences set every colour in turn, and reading them all each time took over a second.)
    for (Entry const& e : entries())
        if (key == QLatin1String(e.key))
            cache().insert(key, colour.isValid() ? QColor(colour.name(QColor::HexArgb)) : e.inUse());
}

void setLight(bool light)
{
    if (s_light == light)
        return;
    s_light = light;
    reload();
}

QColor either(QColor const& dark, QColor const& light)
{
    return s_light ? light : dark;
}

void reload()
{
    fill(cache());
}

QColor markColour(int mark, QColor const& unmarked)
{
    // (1 key, 2 breakdown, 3 in-between, as Drawing::Mark has them.)
    return mark == 1 ? get("timelineKeyMark") : mark == 2 ? get("timelineBreakdownMark") : mark == 3 ? get("timelineInBetweenMark") : unmarked;
}

} // namespace InterfaceColours
