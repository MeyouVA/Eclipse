// Eclipse - the drawing view: shows the current frame and takes pen / mouse input.
#pragma once

#include <cmath>

#include "EclipseExport.h"

#include <QUrl>
#include <QTransform>
#include <QFont>
#include <QPointer>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>
#include <QPainterPath>

#include "canvas/CanvasSettings.h"
#include "model/scene/Scene.h"
#include "model/scene/DrawingObjects.h"
#include "colour/images/ColourTransform.h"

class Document;
class QMenu;
class QPlainTextEdit;
struct LayerEffectSpace;

class ECLIPSE_CANVAS_API Canvas : public QWidget, public CanvasSettings {
    Q_OBJECT

public:

    explicit Canvas(Document* document, QWidget* parent = nullptr);

    // The hints of the morphing shown on this frame with the Morphing tool, where they are in the view.
    QVector<QPointF> morphHintsInView() const;
    // The Morphing tool's hint mode in which a click on a hint takes it away (Delete Morphing Hint Mode).
    static constexpr int kDeleteHints = -1;
    void setArt(Art art);

    void setTool(Tool tool);
    void setLeader(Canvas* leader);
    void followSettings(Canvas const& leader);
    // The palette swatch new strokes and fills are linked to.
    void setSwatch(int id);
    // The pictures of a drawing cut to their parts that are not clear; and scaled to `percent` of their pixels (same size in the scene).
    static int cropPictures(Drawing& drawing);
    static int reducePictures(Drawing& drawing, int percent);
    // Independent Bitmap Colour: on, bitmap layers are painted in the bitmap colour; that colour.
    Q_INVOKABLE void onActionIndependentBitmapColour(bool on);
    Q_INVOKABLE void onActionBitmapColour();
    bool independentBitmapColour() const { return m_independentBitmap; }
    QColor bitmapColour() const { return m_bitmapColour; }
    void setBitmapColour(QColor const& colour);
    // Preferences: the Brush, the Eraser and the Pencil show a circle as big as what they draw round the pointer.
    void setBrushOutline(bool on);
    // Where the line goes next, from where it is towards the pen, at that strength.
    static QPointF stabilised(QPointF line, QPointF pen, int strength);
    void setThicknessStencil(int stencil) { setThicknessStencilOf(m_tool, stencil); }
    void setThicknessStencilOf(int tool, int stencil) { m_stencils[stencilSlot(tool)] = std::clamp(int(stencil), 0, int(StencilCount)); }
    void setCustomStencilOf(int tool, QVector<float> const& profile) { m_customStencils[stencilSlot(tool)] = profile; }
    int thicknessStencilOf(int tool) const { return m_stencils[stencilSlot(tool)]; }
    // A stencil of your own (StencilCount): the thickness at evenly spaced places from the start of the line to its end.
    void setCustomStencil(QVector<float> const& profile) { setCustomStencilOf(m_tool, profile); }
    static float profileThickness(QVector<float> const& profile, double along);
    static void applyProfile(Stroke& stroke, QVector<float> const& profile);
    // The thickness of the first line selected along its length (32 places), for a stencil of your own; empty with none.
    QVector<float> selectedLineProfile() const;
    // The lines selected made wiggly: bent this far to each side (scene units), every so far along; one step to undo.
    void wiggleSelectedLines(double amount, double every, quint32 seed);
    int thicknessStencil() const { return thicknessStencilOf(m_tool); }
    // A stencil's thickness at `along` (0: the start of the line, 1: its end), as a share of the full thickness.
    static float stencilThickness(int stencil, double along);
    // The Pencil's thickness stencil as a profile (32 places); and a line given that thickness along its length.
    QVector<float> pencilTemplateProfile() const;
    static void givePencilTemplate(Stroke& line, QVector<float> const& profile);
    // The stencil laid on a line: each point as thick as the stencil says at its place along it.
    static void applyStencil(Stroke& stroke, int stencil);
    static int addCrossingPoints(QVector<Stroke>& strokes, QVector<int> const& which);
    // The steps, for the tests too: on the pen's samples (before they are fitted), and in `art` (the drawing it goes into).
    static void applyTaperAndSpeed(Stroke& stroke, LineOptions const& options, double zoom);
    static bool trimExtra(Stroke& stroke, Drawing const& art, double reach);
    static bool connectEnds(Stroke& stroke, Drawing const& art, double reach);
    // What the tool in hand makes of how hard the pen is pressed (0 to 1).
    float pressureFor(float raw) const
    {
        float const least = m_tool == Brush ? float(m_minSize) / 100.0f : m_tool == Eraser ? float(m_eraserMinSize) / 100.0f
                            : m_tool == Pencil ? float(m_pencilMinSize) / 100.0f : 0.0f;
        return least + (1.0f - least) * feltPressure(raw);
    }
    static float tiltedPressure(float pressure, double xTilt, double yTilt, int sensitivity)
    {
        double const lean = std::clamp(std::hypot(xTilt, yTilt) / 60.0, 0.0, 1.0);
        return float(pressure * (1.0 + sensitivity / 100.0 * lean * 1.5));
    }
    void setJoinStyle(int join);
    // The join and the two ends new lines get (Tool Properties' Start, End and Join).
    int joinStyle() const { return int(m_join); }
    int startCap() const { return int(m_capStart); }
    int endCap() const { return int(m_capEnd); }
    // A line selected (or the one the Contour Editor works on): its join and ends become the ones in use, so that Tool
    // Properties shows them and they are not changed by choosing what they already are. False when no line is selected.
    bool takeSelectedLineStyle();
    void setStartCap(int cap);
    void setEndCap(int cap);
    void setLineTexture(int texture);
    void setLineTextureAmount(int percent);
    // A crisp edge: the grain frays at the edge of the line but does not fade there, and is not blurred.
    void setLineTextureCrisp(bool crisp);
    void setBrushTexture(int texture);
    void setBrushTextureAmount(int percent);
    void setBrushTextureCrisp(bool crisp);
    // The ramp of the texture, per cent: grain fainter than `low` is no ink, denser than `high` solid ink.
    void setLineTextureRamp(int low, int high);
    void setBrushTextureRamp(int low, int high);
    void setOnionSkin(bool on);
    void setDrawingView(bool on);
    QJsonObject viewState() const;
    void restoreViewState(QJsonObject const& state);
    // The Stage view as a host stores it: zoom, turn, flip and the picture point at the middle of the view.
    bool viewFitted() const { return m_fitted; }
    double viewZoom() const { return m_zoom; }
    double viewRotation() const { return m_viewRotation; }
    bool viewMirrored() const { return m_mirror; }
    QPointF viewCentre() const;
    void showView(double zoom, double rotation, bool mirror, QPointF centre);
    void setPlaneProjection(QTransform const& projection);
    void paintPlane(QPainter& painter);
    void cancelPlaneInput();
    bool planeInputActive() const { return m_drag != DragNone || m_bending || m_polyActive; }
    // Optional host preflight for new Text presses, before any automatic drawing conversion.
    void setDrawingPressGuard(std::function<bool(Tool)> allow) { m_drawingPressGuard = std::move(allow); }
    bool textEntryActive() const { return m_textEntry != nullptr; }
    QPlainTextEdit* textEntryEditor() const;
    // Hosts may accept text while the current drawing is still bound. False leaves an uneditable entry intact.
    bool commitTextEntry();
    void discardTextEntry();
    struct TextArtwork {
        // An unchanged existing text object has no replacement drawing.
        std::optional<Drawing> drawing;
        QString undoLabel;
    };
    // Prepare the same editable outlines as Enter without changing the editor or drawing.
    std::optional<TextArtwork> textEntryArtwork() const;
    // While playing, nothing but the frame itself is shown (no onion skin, no editing).
    void setPlaying(bool playing);
    bool showsPlanningControls() const { return !m_playing && (m_showControl || m_tx.controlPointsOnSelected); }

    void fitToWindow();
    // Where a point of the scene is in the widget.
    QPointF mapFromScene(QPointF scenePos) const { return viewTransform().map(scenePos); }
    QPointF mapToScene(QPointF widgetPos) const { return toScene(widgetPos); }

    // The points picked with the Contour Editor besides contourPoint(), on the same curve.
    QVector<int> contourPointsPicked() const;
    void clearSelection();
    QPointF contourHandlePos(int handle) const;
    void setAutoFlatten(bool on) { m_autoFlatten = on; }
    int removeDirt(double size);
    int closeGaps(double gap);
    bool autoMatte(double radius, int source = Drawing::LineSheet, int destination = Drawing::ColourSheet);
    // The same on every drawing of the layer, one step of undo (how many drawings were given one).
    int autoMatteAll(double radius, int source = Drawing::LineSheet, int destination = Drawing::ColourSheet);
    void setPaintAllDrawings(bool on) { m_paintAll = on; }
    // The eraser rubs out of the line art and the colour art at once.
    void setEraserBothArts(bool on) { m_bothArts = on; }
    // The Select tool and the Cutter take from the line art and the colour art at once.
    Q_INVOKABLE void setSelectBothArts(bool on);
    // Pictures lie with the line art: they can be taken when it is (one of) the sheets worked on.
    bool picturesHere() const { return m_art == LineArt || bothArtsNow() || bitmapNow(); }
    // A picture of the current drawing that belongs to the art being worked on (painted pixels belong to one art layer).
    bool pictureHere(Picture const& picture) const
    {
        int const mine = sheetOf(m_art);
        return !picture.painted ? m_art == LineArt || bothArtsNow()
                                : picture.sheet == mine || (bothArtsNow() && (picture.sheet == Drawing::LineSheet || picture.sheet == Drawing::ColourSheet));
    }
    // The layer worked on is a bitmap layer, and its pixels are what the tools reach (they lie with the line art).
    bool bitmapNow() const;
    QPointF controlPointPos(int key, int control) const;
    bool controlPointAt(QPointF widgetPos, int* key, int* control) const;
    QPointF controlPointFromView(int key, int control, QPointF widgetPos) const;
    void pickControlPoint(int key, int control);
    // From the scene to the view (for checking where things are shown).
    QTransform viewTransformForTest() const { return viewTransform(); }
    void setPaintAllLayers(bool on) { m_paintLayers = on; }
    void setPermanentSelection(bool on);
    void setStampScale(int percent)
    {
        m_stampScale = percent;
        update();
    }
    void setStampRandom(bool on) { m_stampRandom = on; }
    // Makes a stamp of these drawings (each kept about its own middle), and takes it in hand.
    void createStampFrom(QVector<Drawing> const& drawings);
    void clearStamp();
    // The stamp of the user's own is kept between sessions: taken up again when the program starts.
    void loadStamp();
    QStringList stampNames() const;
    int currentStamp() const;
    void chooseStamp(int index);
    void removeStamp(int index);
    bool keepsColour(int swatch) const;
    int removeHair(double length);
    void setDropperAllLayers(bool on) { m_dropperAllLayers = on; }
    void setWeightRadius(double radius) { m_weightRadius = std::max(1.0, radius); }
    void setDrawBehind(bool on) { m_drawBehind = on; }
    void setBrushShapes(bool on) { m_brushShapes = on; }
    // Where a plain guide (a place in Scene::guides) crosses the view, level with `widgetPos`: to take hold of it.
    QPointF guideLineInView(int guide, QPointF widgetPos) const;
    void setActiveGuide(int index);
    // Where a point of the guide in use is in the view (a null point when there is none).
    QPointF guidePointInView(int point) const;
    void setPreview(QVector<QImage> const& frames);
    // The frame as that mode shows it, the size of the scene's frame.
    static QImage modeImage(Scene const& scene, int frame, ViewMode mode);
    // The Render View's picture of a frame: kept, or rendered now (roughly first, with progressive rendering).
    QImage renderViewImage(int frame);
    void finishRender();
    // Snapshots: the frame as rendered, kept to compare later work with - shown in the view in place of the frame.
    void takeSnapshot();
    Q_INVOKABLE void onActionTakeSnapshot(QString slot);
    Q_INVOKABLE void onActionShowSnapshot(QString slot);
    Q_INVOKABLE void onActionHideSnapshot() { setShowSnapshot(false); }
    void setShowSnapshot(bool on) { m_showSnapshot = on && hasSnapshot(); update(); emit snapshotChanged(); }
    bool registrationGuideContext() const;
    bool hasRegistrationGuide() const { return !m_registrationGuide.isNull(); }
    int registrationGuideFrame() const { return m_registrationGuideFrame; }
    QSize registrationGuideSize() const { return m_registrationGuide.size(); }
    bool registrationGuideShown() const { return m_registrationGuideShown; }
    int registrationGuideOpacity() const { return m_registrationGuideOpacity; }
    bool setRegistrationGuide(QImage image, int frame);
    void setRegistrationGuideShown(bool shown);
    void setRegistrationGuideOpacity(int percent);
    void clearRegistrationGuide();
    Q_INVOKABLE void onActionNoZDragging(bool on) { m_noZDrag = on; }
    // The Transform tool: its options and preferences; the other layers it works on along with the current one.
    TransformOptions const& transformOptions() const { return m_tx; }
    bool animatesPoints() const { return m_animatePoints; }
    void setTransformOptions(TransformOptions const& options);
    QVector<int> transformLayers() const { return m_transformLayers; }
    void setTransformLayers(QVector<int> const& layers);
    // The layer the animation tools move for `layer`: the peg above it in Peg Selection Mode, or when it is not to be animated (-1: none).
    int animationTarget(int layer) const;
    static int changedParts(Pose const& a, Pose const& b);
    Q_INVOKABLE void onActionPegSelectionMode(bool on);
    // Element Mode: the layer clicked is moved itself (Peg Selection Mode and Animate Using Animation Tools are passed over).
    Q_INVOKABLE void onActionElementMode(bool on);
    // View > Show > Deformation Mesh: the current layer's drawing with a lattice over it, bent as its deformers bend it.
    Q_INVOKABLE void onActionShowDeformationMesh(bool on) { m_deformationMesh = on; update(); }
    // Show All Deformers: the bones and curve deformers of every layer shown, not those of the current layer alone;
    // Show Current Deformers and Hide All Others turns that off.
    Q_INVOKABLE void onActionShowAllDeformers(bool on) { m_allDeformers = on; update(); }
    Q_INVOKABLE void onActionShowCurrentDeformers();
    bool showsAllDeformers() const { return m_allDeformers; }
    // The bone chosen with the Rigging or IK tool (-1: none).
    int currentBone() const { return m_bone; }
    bool deformationMeshShown() const { return m_deformationMesh; }
    // The lattice the deformation mesh shows (in the layer's coordinates, bent), empty when the layer is not deformed.
    QVector<QPolygonF> deformationMesh(int layer, int frame) const;
    // Adjust Tip to Camera (Pencil, Brush): the size set is the size seen through the camera, whatever the layer's scale or depth.
    void setTipToCamera(int tool, bool on);
    bool tipToCamera(int tool) const { return tool == Pencil ? m_pencilTipToCamera : tool == Brush ? m_brushTipToCamera : false; }
    double tipWidth() const;
    // The layer whose artwork is under a place of the view (-1: none).
    int layerAt(QPointF widgetPos) const { return layerUnder(toScene(widgetPos)); }
    // Which of `urls` are pictures that can be read in.
    static QStringList pictureFiles(QList<QUrl> const& urls);
    // Preferences: a preview the scene has changed since is still played, washed, until it is rendered again.
    void setWashStalePreview(bool on) { m_washStalePreview = on; }
    bool washesStalePreview() const { return m_washStalePreview; }
    void setPreviewStale(bool stale) { m_previewStale = stale; update(); }
    bool previewStale() const { return m_previewStale; }
    bool elementMode() const { return m_tx.elementMode; }
    // Select tool: what is selected stays selected on other frames (Permanent Selection), from the menus.
    Q_INVOKABLE void onActionPermanentSelection(bool on) { setPermanentSelection(on); }
    // The selected lines' pencil texture: which one, how much shows, crisp or soft, and its ramp, in one window.
    Q_INVOKABLE void onActionAdjustLineTexture();
    // The Static Camera Transform tool's drag: how far the camera goes in what it hangs from, and in depth.
    Q_INVOKABLE void onActionLockSelection(bool on);
    Q_INVOKABLE void onActionShowTransformControls(bool on);
    Q_INVOKABLE void onActionDisablePivotManipulator(bool on);
    Q_INVOKABLE void onActionMovePivotToCursor();
    Q_INVOKABLE void onActionResetDrawingPivot();
    void nudgeLayer(QPointF direction, bool far);
    // The Drawing Pivot tool sets the pivot of every drawing of the layer, not just the current one.
    void setPivotAllDrawings(bool on) { m_pivotAllDrawings = on; }
    // Reposition Drawing: the Reposition tool moves the current drawing only, not every drawing of the layer.
    void setRepositionCurrent(bool on) { m_repositionCurrent = on; }
    bool pivotAllDrawings() const { return m_pivotAllDrawings; }
    // The keyframe or control point before or after the one picked on the motion path: picked, and the frame it is on.
    bool stepPathPoint(int direction, int* frame);
    bool pickNearestControlPoint();
    int pickedControlKey() const { return m_cpKey; }
    int pickedControlIndex() const { return m_cpIndex; }
    void setLasso(bool on);
    // The box round what is selected, in the coordinates of the drawing; null with nothing selected.
    QRectF selectionRect() const { return hasSelection() ? selectionBounds() : QRectF(); }
    // Moves and stretches what is selected so that it fills this box.
    void setSelectionRect(QRectF const& box);
    // Where a corner of the selection's box is in the view (0: top left, then round to the right; (-1, -1): none selected).
    QPointF selectionCorner(int corner) const;
    // These lines, painted areas and pictures of the current drawing selected (indices into it).
    void setSelection(QVector<int> const& strokes, QVector<int> const& fills, QVector<int> const& pictures = {});
    // Turns what is selected about its middle, clockwise.
    void rotateSelection(double degrees);
    void copySelection();
    void cutSelection();
    // The art selected, taken out of the drawing (one step of undo named `text`) and handed back; empty when none can be.
    Drawing takeSelection(QString const& text);
    // Zooms about the middle of the view.
    void zoomBy(double factor);
    // Zoom In and Zoom Out: about the pointer when it is over the view and the preferences say so; otherwise about the middle.
    void zoomByShortcut(double factor);
    // The same, keeping the point of the view under `anchor` where it is.
    void zoomAt(QPointF anchor, double factor);
    void rotateView(double degrees);
    void setOnionRange(int previous, int next);
    // How strongly the onion skin shows, 5 to 100 per cent.
    void setOnionOpacity(int percent);
    void setOnionStrength(bool after, int step, int percent);
    // Where the pivot of a layer is in the view on the current frame.
    QPointF pivotInView(int layer) const;
    // Ends the polyline being laid down: kept (when it has two points), or thrown away.
    void finishPolyline(bool keep);

    void setApplyToAllDrawings(bool on) { m_applyAll = on; }
    // The Select tool: what is moved, scaled, turned or deleted changed the same in the layers synced with this one, or in every visible drawing layer.
    void setApplyToSyncedLayers(bool on) { m_applySynced = on; }
    void setApplyToVisibleLayers(bool on) { m_applyVisible = on; }
    // Onion skin by frame: the frames just before and after, instead of the neighbouring drawings.
    void setOnionByFrame(bool on);
    // The drawings before and after as outlines only: the edges of their paint and the paths of their lines.
    void setOnionOutlines(bool on);
    void setOnionOriginal(bool on);
    void setOnionOthers(bool on);
    void setOnionWash(bool on);
    // How the onion skins are drawn: 0 in the onion colours, 1 in their own colours, 2 as coloured outlines.
    void setOnionStyle(int style);
    int onionStyle() const { return m_onionOutlines ? 2 : m_onionOriginal ? 1 : 0; }
    void setApplyToOnionRange(bool on);
    // The drawings of the layer worked on that the onion skin shows now (by index in the layer).
    QSet<int> onionDrawings() const;
    // Only the drawings marked so (Drawing::Mark) are shown before and after; NoMark: all of them.
    void setOnionMark(int mark);
    void setOnionColours(QColor const& before, QColor const& after);
    // The colour of the view around the frame of the camera (Preferences > Colours).
    void setBackdrop(QColor const& colour);
    // The light table: how strongly the layers that are not being drawn on show, 10 to 90 per cent.
    void setLightTableWash(int percent);
    void setOnionStepColour(bool after, int step, QColor const& colour);
    QColor onionStepColour(bool after, int step) const;
    void addText(QPointF layerPos, QString const& text);
    int gradientPicked() const { return gradientValid() ? m_gradFill : -1; }
    // ... or the line whose gradient it has in hand (-1: none, or an area).
    int gradientLinePicked() const { return gradientValid() ? m_gradStroke : -1; }

    int pointThickness() const;
    void setPointThickness(int percent);
    static bool canPaste();
    // The sheet of a drawing an art layer of the view stands for (Drawing::Sheet).
    static int sheetOf(Art art);

    // Renders one frame of a scene the way the canvas shows it, without the editing aids.
    static void paintFrame(QPainter& painter, Scene const& scene, int frame);
    // From the scene to what camera `camera` (a layer) would show, as the scene's own camera does with cameraTransform.
    static QTransform viewedThrough(Scene const& scene, int camera, int frame);
    static void setBlursEnabled(bool on);
    static bool blursEnabled();
    // Whether frames are painted for the view itself (on) or rendered (off, the default), for what shows only in one of them.
    static void setViewing(bool on);
    static bool viewing();
    static void setFocusEnabled(bool on);
    static bool focusEnabled();
    static void setToneHighlightEnabled(bool on);
    static bool toneHighlightEnabled();
    static void setColourOverrideEnabled(bool on);
    static bool colourOverrideEnabled();
    // Preferences > Render: what the Camera view leaves out to be quicker (renders keep it), and pencil textures everywhere.
    enum RenderSwitch : unsigned {
        ViewCutters = 1,            // cutters and mask effects
        ViewTextures = 2,           // gradients and textures of colours in drawings: the colour alone
        ViewPencilTextures = 4,     // pencil textures of lines and brush strokes
        ViewLineThickness = 8,      // lines of changing thickness drawn even
        ViewEffects = 16,           // every effect (the frame shown without effects)
        ViewSmoothPictures = 64,    // pictures in drawings scaled smoothly (off: to the nearest pixel)
        ViewOnlySwitches = 31 | 64,
        LineTextures = 32,          // pencil textures, in renders too
    };
    // Preferences > Render: the Camera view's edges smoothed (Full Scene Antialiasing), and with their fine edge even while things move.
    void setViewAntialiasing(bool on, bool quality)
    {
        m_viewAntialias = on;
        m_viewQuality = quality;
        update();
    }
    // The display and view the Camera view shows the working space through (colour management on).
    void setViewColourSpace(QString const& display, QString const& view)
    {
        m_viewDisplay = display;
        m_viewView = view;
        update();
    }
    QString viewDisplay() const { return m_viewDisplay; }
    QString viewView() const { return m_viewView; }
    // What the Camera view is put through on its way to the screen (none when the scene is not colour managed).
    Cms::Transform viewColourTransform(QString* error = nullptr) const;
    static void setRenderSwitch(RenderSwitch which, bool on);
    static bool renderSwitch(RenderSwitch which);
    // Whether the preferences leave this kind of effect out (blurs, focus, tone and highlight, colour override).
    static bool switchedOff(Effect::Type type);
    static bool paintGraph(QPainter& painter, Scene const& scene, int frame);
    // The painted pixels of a drawing's art layer traced into filled shapes of their colours (the pixels gone); false when there were none.
    static bool vectorizeSheet(Drawing& drawing, int sheet);
    static void paintDrawing(QPainter& painter, Scene const& scene, Drawing const& drawing, double opacity,
                             QColor const* tint = nullptr);
    static void paintLayerDrawing(QPainter& painter, Scene const& scene, int layer, int frame, Drawing const& drawing,
                                  double opacity, QTransform const& sceneToDevice, bool everySheet = false, bool cameraClipping = true);
    static void paintStroke(QPainter& painter, Stroke const& stroke, QBrush const& color);
    // Pasted artwork in colours the scene lacks: those colours made again (colour recovery), asking first when interactive.
    static inline bool s_colourRecovery = true;
    static inline bool s_interactiveRecovery = false;
    // Whether artwork (not cells) was copied last.
    static bool artworkCopiedLast();
    static void setArtworkCopiedLast(bool artwork);
    static QVector<Stroke> wallsOf(Drawing const& drawing, int sheet);
    static void underShapes(QVector<QPolygonF>& outlines, Drawing const& drawing);
    // Where new bucket paint goes among the fills: under the shapes with paint of their own (brush shapes, Auto Fill).
    static int underIndex(Drawing const& drawing);
    static quint64 wallsKey(QVector<Stroke> const& walls);
    static QVector<QPolygonF> fineOutlinesOf(Fill const& fill, QVector<Stroke> const& walls, quint64 key);
    static void paintFill(QPainter& painter, Fill const& fill, QBrush const& color);
    // The tips of a Photoshop brush file (.abr, versions 6 to 10: its sampled brushes), as pictures; none when it is not one.
    static QVector<QImage> readAbr(QString const& path, QString* why = nullptr);
    static void rasterize(Drawing& drawing, int sheet, Scene const& scene, double fineness, QRectF const& canvas);
    // The painted pixels of a drawing made finer or coarser by `factor` (2: twice as many each way); the picture stays as big.
    static void resampleBitmaps(Drawing& drawing, double factor);
    // Where the pixels of a new bitmap drawing of the current layer lie, on the layer; and how many to a unit of the scene.
    QRectF bitmapArea() const;
    double bitmapFineness() const;
    QRectF contourControlBox() const;
    QPointF contourControlInView(int which) const;
    // The gesture from a to b done on the lines of `drawing` (a CutterGesture); whether anything changed.
    static bool gestureCut(Drawing& drawing, QPointF a, QPointF b, int gesture, int tip);
    // Whether a path drawn with the Cutter is a gesture: long enough on the screen, and near enough straight.
    static bool isGesture(QPolygonF const& path, double zoom);
    void nudgeSelectionThickness(bool thicker, bool more);
    static bool pushLine(Drawing& drawing, Stroke const& highlight, int mode, double reach);
    static void multiplyThickness(Stroke& line, double multiplier, bool tips, double tipExtra);
    static QPointF insideOf(QVector<QPolygonF> const& outlines);
    static bool segmentAt(Stroke const& line, QPointF p, double reach, int& segment, double& t);
    static Stroke bentSegment(Stroke line, int segment, double t, QPointF by);
    // The smoothing for a line drawn pressing so hard on the whole (0 to 1).
    int smoothingFor(double pressure) const
    {
        if (!m_pressureSmoothing)
            return m_smoothing;
        double const share = m_minSmoothing / 100.0 + (1.0 - m_minSmoothing / 100.0) * std::clamp(pressure, 0.0, 1.0);
        return int(std::lround(m_smoothing * share));
    }
    static void smoothOpacity(Stroke& line, int percent);
    // The pen's line: its corners marked, its tremble smoothed between them, and the line as it is shown while it is drawn.
    static void markCorners(QVector<StrokePoint>& points, double degrees, double pixel);
    static void smoothSamples(QVector<StrokePoint>& points, double spread);
    static void easeThickness(QVector<StrokePoint>& points, double width);
    void settlePenLine(Stroke& line) const;
    double meanPressure() const;
    double penTolerance() const;
    // How quick the line is, 0 to 1, by how far apart its samples are.
    double penHaste() const;
    // From this much Smoothing on, a pen line is fitted between its marked corners.
    static constexpr int kFitFrom = 10;
    static constexpr int kQuickSamples = 250;
    Stroke penLineNow() const;
    static QVector<StrokePoint> evenlySampled(QVector<StrokePoint> const& samples, double step);
    // The artwork of those layers on this frame, on the current layer (empty with none).
    QPainterPath overlayMask() const;
    // What is selected moved by so much, as one step (with Reposition All Drawings: all of every drawing of the layer).
    void moveSelectionBy(QPointF by, QString const& text) { transformSelection(QTransform::fromTranslate(by.x(), by.y()), text); }

public slots:
    // Rigging > Deformation > Animate Points: with Animate on, the Contour Editor moves the drawing's own points on a keyframe of this frame.
    void onActionAnimatePoints(bool on);
    void onActionResetPoints();
    // View > Show Contour Editor Controls.
    void onActionShowContourControls(bool on)
    {
        setContourControls(on);
        emit toolSettingsChanged();
    }
    // The Select tool's Scale Pencil Line Thickness, switched from the menu (or its shortcut).
    void onActionScalePencilThickness(bool on)
    {
        setScaleThickness(on);
        emit toolSettingsChanged();
    }
    // Drawing > Overlay Brush Mode.
    void onActionOverlayBrushMode(bool on)
    {
        m_overlayBrush = on;
        emit toolSettingsChanged();
    }
    // Copy Thickness: how thick the first line selected is along its length; Paste Thickness: the lines selected made so.
    void onActionCopyThickness();
    void onActionPasteThickness();
    void setCurrentCell(int layer, int frame);
    int morphHere() const;
    // The layer and the frame the view works on.
    int currentLayer() const { return m_layer; }
    int currentFrame() const { return m_frame; }
    Document* document() const { return m_document; }
    // Whether the drawing on the current frame of the current layer can be changed.
    bool canEditCurrentDrawing() const { return canEditDrawing(); }
    // The Objects view: what is selected, as things of the current drawing (real indices, each with its sheet); and selecting
    // such things (the art they belong to becomes the one worked on).
    QVector<DrawingObjects::Ref> selectedObjects() const;
    void selectObjects(QVector<DrawingObjects::Ref> const& refs);
    int morphGroup() const { return m_morphGroup; }
    void setMorphGroup(int group);
    // The Morphing tool: the type a new hint is (Morph::HintType), or kDeleteHints: a click on a hint takes it away.
    int hintMode() const { return m_hintMode; }
    void setHintMode(int mode);
    // Hide Hints: the hints not shown (nor placed) for now.
    bool hintsHidden() const { return m_hintsHidden; }
    void setHintsHidden(bool hidden);
    // Show Other Morphing Key Drawing: on a key drawing of a morphing, the other one in a thumbnail in a corner.
    bool otherKeyShown() const { return m_otherKeyShown; }
    void setOtherKeyShown(bool shown);
    // Show Morphing Layer in Place: the morphing layer chosen not drawn again on top of the rest.
    bool morphLayerInPlace() const { return m_morphLayerInPlace; }
    void setMorphLayerInPlace(bool inPlace);
    // Show Scan Information: what the drawing on the current cell was scanned from, in a corner of the view.
    bool scanInfoShown() const { return m_scanInfoShown; }
    void setScanInfoShown(bool shown);
    // Show Particles as Dots: the view draws each particle as a dot (quicker); renders are not changed.
    bool particlesAsDots() const { return m_particleDots; }
    void setParticlesAsDots(bool dots) { m_particleDots = dots; update(); }
    int morphShapeAt(QPointF drawingPos) const;

    // ---- what the menus call (this view is the "camera" responder) -------------------
    void cut() { cutSelection(); }
    void copy() { copySelection(); }
    void paste();
    void pasteInPlace();
    void deleteSelection();
    void selectAll();
    void deselectAll() { clearSelection(); }
    void onActionZoomIn() { zoomByShortcut(1.25); }
    void onActionZoomOut() { zoomByShortcut(0.8); }
    void onActionResetView() { fitToWindow(); }
    void onActionToggleOnionSkin(bool on) { setOnionSkin(on); }
    void onActionRotateViewCW() { rotateView(30.0); }
    void onActionRotateViewCCW() { rotateView(-30.0); }
    void onActionMirrorView(bool on);
    void onActionResetRotation() { rotateView(-m_viewRotation); }
    void onActionResetZoom() { setZoomPercent(m_defaultZoom); }
    // The zoom as shown (per cent): of the frame's real size when paper zoom is on.
    double zoomPercent() const;
    void setZoomPercent(double percent);
    double zoomUnit() const;
    // Shift and Trace and the Desk.
    void onActionShiftTrace(bool on);
    void onActionShiftTraceManipulator();
    void onActionShiftTraceReset();
    void onActionShiftTraceVisibility();
    void onActionShiftTraceMove(QString const& way);
    void onActionShiftTraceMoveTool() { setTool(ShiftTrace); }
    void onActionClearShiftTrace();
    void setTraceTarget(int layer, int drawing);
    // Where a drawing of the onion skin or the Desk is shown: its own place, or (Shift and Trace on) where it was moved to.
    QTransform traceOf(int layer, int drawing) const;
    bool traceHidden(int layer, int drawing) const { return m_traceHidden.contains({layer, drawing}); }
    void onActionPerformZoom(QString const& way) { zoomBy(way == QLatin1String("out") ? 1.0 / 1.5 : 1.5); }
    void onActionResetPan();
    void onActionSmoothFast();
    void onActionPumpThickness();
    void onActionMergePencilLines();
    void onActionJoinPencilLines();
    void onActionSplitPencilLine();
    void onActionReversePencilThickness();
    // Drawing > Pencil Line Wiggle...: asks how much, then wiggles the lines selected.
    void onActionPencilLineWiggle();
    // Soft tips: the lines selected (or every line of every drawing of the layer) fade in at their start and out at their end.
    void onActionSetPencilSoftTip();
    void onActionSetPencilSoftTipAllDrawings();
    static void softenTips(Stroke& line, double share);
    // The Eraser's tip: round, or square (a square swept along the eraser's path).
    void setEraserSquare(bool square) { m_eraserSquare = square; update(); }
    bool eraserSquare() const { return m_eraserSquare; }
    // The area a stretch of the eraser's path covers, with the tip it has.
    QVector<QPolygonF> eraserArea(Stroke const& path) const;
    void onActionDeflateThickness();
    void onActionSetThickness();
    void onActionDeleteNonSelection();
    void setPasteBehaviour(int how) { m_pasteBehaviour = std::clamp(how, 0, 2); }
    int pasteBehaviour() const { return m_pasteBehaviour; }
    // The view moved so that what is under the pointer is in the middle of it.
    void onActionRecentre();
    void onActionQuickCloseup();
    // What is selected, in the middle of the view and as big as it will go.
    void onActionFrameSelection();
    void onActionSnapAndAlign(bool on) { m_snapAlign = on; emit toolSettingsChanged(); }
    void onActionAutoFillInside(bool on) { m_lineAutoFill = on; emit toolSettingsChanged(); }
    bool inQuickCloseup() const { return m_closeup; }
    // The same, about a place of the view rather than the pointer.
    void recentreOn(QPointF widgetPos);
    void quickCloseupAt(QPointF widgetPos);
    void setMiddleButtonPans(bool on) { m_middlePans = on; }
    bool middleButtonPans() const { return m_middlePans; }
    // Preferences (Colours): of bones, and of the bone or joint picked.
    void setBoneColours(QColor const& bone, QColor const& selected)
    {
        m_boneColour = bone;
        m_boneSelectedColour = selected;
        update();
    }
    QColor boneColour() const { return m_boneColour; }
    QColor boneSelectedColour() const { return m_boneSelectedColour; }
    // Render View: Auto Render, the preview resolution (1, 2, 4 or 8 times smaller), a rough picture first, how much it keeps.
    void setAutoRender(bool on);
    bool autoRender() const { return m_autoRender; }
    void setPreviewReduction(int factor);
    int previewReduction() const { return m_renderReduce; }
    void setProgressiveRender(bool on);
    bool progressiveRender() const { return m_progressiveRender; }
    void setRenderCacheSize(int megabytes);
    void clearRenderCache();
    // How many frames the Render View keeps, and how many megabytes they take.
    int renderCacheFrames() const { return int(m_renderFrames.size()); }
    double renderCacheMegabytes() const { return m_renderFrames.totalCost() / 1024.0; }
    // The Render View's picture is of the scene as it was (Auto Render is off and the scene has changed since).
    bool renderStale() const { return m_renderStale; }
    // Renders the current frame again for the Render View (View > Render Current Frame).
    void renderCurrentFrame();
    // The Camera view's time limits: effects (ms) and the whole picture (ms), 0 for none; off switches both off for now.
    void setViewTimeouts(int effectsMs, int drawMs);
    void setViewTimeoutOff(bool off);
    bool viewTimeoutOff() const { return m_timeoutOff; }
    // The last picture of the view ran past its time limits: effects were left out, or layers.
    bool viewTimedOut() const { return m_timedOut; }
    bool viewIncomplete() const { return m_incomplete; }
    void setPerformanceReport(bool on)
    {
        m_performanceReport = on;
        update();
    }
    bool performanceReport() const { return m_performanceReport; }
    // How long the last picture of the view took to draw (milliseconds).
    double lastDrawTime() const { return m_lastDrawMs; }
    void onActionShowGrid(bool on);
    // Which grid: 0 twelve fields, 1 sixteen fields, 2 sixteen across by twelve down, 3 squares.
    void onActionGridKind(int kind);
    void onActionGridOutlineOnly(bool on);
    // Behind the drawings instead of over them.
    void onActionGridUnderlay(bool on);
    void onActionGridWorld(bool on);
    // Touch: a pinch zooms the view, so much for so much pinching.
    void setGestures(bool on, int sensitivity);
    // Drawing > Change Vector Drawing Brush Resolution: the pictures of the brush in this drawing, or every drawing of the layer, made of more or fewer pixels.
    void onActionChangeBrushResolution();
    // Everything drawn shown as a dark shape, to judge its outline.
    void onActionBacklight(bool on);
    // Layers that are locked shown as outlines, so that they do not hide what is worked on.
    void onActionOutlineLocked(bool on);
    bool outlinesLocked() const { return m_outlineLocked; }
    void onActionShowSymbolPivot(bool on);
    // Show > BBox Selection Style: what is selected is told by its box alone - no line drawn over each thing.
    void onActionBBoxSelectionStyle(bool on)
    {
        m_bboxSelection = on;
        update();
    }
    bool bboxSelectionStyle() const { return m_bboxSelection; }
    // Hide Selected / Show Hidden: layers left out of the Camera and scene planning views (never out of what is rendered).
    void setViewHidden(QSet<int> const& ids);
    QSet<int> viewHidden() const { return m_viewHidden; }
    bool hiddenInView(int layer) const;
    void onActionShowSafeArea(bool on);
    void onActionLightTable(bool on);
    // View > Magnifier: a box beside the pointer showing what is under it, enlarged (Preferences: Paper Zoom).
    void onActionMagnifier(bool on);
    // Drawing > Create Breaking Triangles: brush shapes broken where they branch, a triangle at each branching and a piece for each branch.
    void onActionCreateBreakingTriangles();
    // Select tool: the gradient of the area (or line) selected kept, for Use Stored Colour Gradient.
    void onActionStoreColourGradient();
    // Edit > Copy / Paste Texture/Gradient Matrix: where the gradient of what is selected lies, kept, and given to what is selected.
    void onActionCopyGradientMatrix() { onActionStoreColourGradient(); }
    void onActionPasteGradientMatrix();
    // Edit > Filter Current Selection: what is selected kept to its lines, its paint, its pictures or the colour in hand.
    void onActionFilterSelection();
    // The Brush's paper texture: its scale (percent), aligned with the drawing's paper or not, additive or not.
    void setBrushTextureScale(int percent);
    void setBrushTextureAligned(bool on);
    void setBrushTextureAdditive(bool on);
    // A new brush shape given the Brush's paper texture settings.
    void brushTextureOn(Fill& shape) const;
    // The areas `which` of a drawing broken at their branchings (the drawing's units drawn so many pixels each to find them); how many branchings.
    static int breakAtJunctions(Drawing& drawing, QVector<int> const& which, double pixelsPerUnit);
    // The Envelope tool's grid: its points over what is selected, row by row (and the box they stand on).
    QVector<QPointF> selectionGrid(QRectF* box = nullptr) const;
    // A place under the grid moved: where it goes as the points the grid stood on went from `rest` to `now`.
    static QPointF gridMapped(QPointF q, QRectF const& box, int rows, int columns, QVector<QPointF> const& now);
    void updateMagnifier(QPointF widgetPos);
    bool magnifying() const;
    // The most the view zooms in: with paper zoom, no more than so many times the frame's real size.
    double zoomMost() const;
    // The layer being drawn on painted over the others, whatever its place among them.
    void onActionCurrentDrawingOnTop(bool on);
    // What lies outside the camera frame darkened.
    void onActionCameraMask(bool on);
    // The pivot and the bones of the current layer shown whatever tool is in hand.
    void onActionShowControl(bool on);
    // That put away again, and nothing selected.
    void onActionHideAllControls();
    // How many drawings before and after the current one the onion skin shows.
    void onActionOnionAddPrevious() { setOnionRange(m_onionPrev + 1, m_onionNext); }
    // So many drawings before, or after (a number, as words in the menu have it: "0" to "3").
    void onActionOnionPrevious(QString const& count) { setOnionRange(count.toInt(), m_onionNext); }
    void onActionOnionNext(QString const& count) { setOnionRange(m_onionPrev, count.toInt()); }
    // "frames" or "drawings": what counts as the one before.
    void onActionOnionBy(QString const& what) { setOnionByFrame(what == QLatin1String("frames")); }
    void onActionOnionOthers(bool on) { setOnionOthers(on); }
    void onActionOnionStyle(QString const& style) { setOnionStyle(style.toInt()); }
    void onActionOnionWash(bool on) { setOnionWash(on); }
    void onActionApplyToOnionRange(bool on) { setApplyToOnionRange(on); }
    void onActionOnionReducePrevious() { setOnionRange(m_onionPrev - 1, m_onionNext); }
    void onActionOnionReduceNext() { setOnionRange(m_onionPrev, m_onionNext - 1); }
    void onActionOnionAddNext() { setOnionRange(m_onionPrev, m_onionNext + 1); }
    // Joins the selected painted areas of one colour into one area.
    void onActionFlatten();
    void onActionFlattenDrawing();
    void onActionFlattenAllDrawings();
    void onActionFlattenRemoveExtra();
    // The lines with no thickness of the art in hand (of the selection, when there is one) taken away.
    void onActionRemoveInvisibleLines();
    // File > Optimize > Optimize Drawings: every drawing of the scene flattened, rid of its invisible lines, its pictures cropped.
    void onActionOptimizeDrawings();
    // Drawing > Optimize: the drawing's pictures cut to what of them shows, or made of fewer pixels.
    void onActionCropBrushTextures();
    void onActionReduceTextureResolution();
    // Drawing > Convert > Convert to Bitmap Drawing: the art layer being worked on, painted into its pixels.
    void onActionConvertToBitmap();
    // Layer: every drawing of the layer made as its art layers are - those that are bitmap ones painted into pixels.
    void onActionMatchArtLayerType();
    // Bitmap art made vector: the painted pixels of the current art layer traced into shapes; and every drawing of the layer, which becomes a vector layer.
    void onActionConvertToVector();
    void onActionConvertToVectorLayer();
    // Drawing > Change Bitmap Drawing Resolution...: the pixels of the drawing finer or coarser.
    void onActionBitmapResolution();
    // The same, said how: so much finer (2: twice), on this drawing or every drawing of the layer.
    void changeBitmapResolution(double factor, bool allDrawings);
    // The Contour Editor's picked point taken out of its joint: a point of its own line only, from then on.
    void onActionBreakJoint();
    // Overlay art to underlay art and back (from the line or colour art: to the overlay).
    void onActionSwitchOverlayUnderlay() { setArt(m_art == OverlayArt ? UnderlayArt : OverlayArt); }
    void onActionAutoColourArt(bool on) { m_autoColourArt = on; }
    void onActionCopyArt();
    void onActionCopyArtSettings();
    // What is selected made one group (picked together from then on); and groups among it taken apart.
    void onActionGroupArtwork();
    void onActionCreateColourArt();
    // A point dragged with the Contour Editor goes onto a point of another line or contour that is near.
    void onActionSnapToContour(bool on) { m_snapContour = on; }
    // Snap to Contour onto the art of every visible drawing layer, not only the current one's.
    void onActionSnapAllLayers(bool on) { m_snapAllLayers = on; }
    // The Pencil Editor's mode: Adjust Opacity (true) or Adjust Thickness.
    void setPencilEditorOpacity(bool on);
    // The Pencil Editor: the thickness point picked (-1, -1: none), and taking it away (Delete). False when there is none to take
    // (or the line has only that one).
    QPoint pickedThicknessPoint() const { return QPoint(m_thickPickedStroke, m_thickPickedKey); }
    void pickThicknessPoint(int stroke, int key);
    bool removePickedThicknessPoint();
    // The picked point's thickness made `factor` times what it was before it was edited (0: none, the point kept).
    bool scalePickedThicknessPoint(double factor);
    // How thickness points go on to the next: new ones, and the one picked (ThicknessPoint::Interpolation).
    int thicknessInterpolation() const { return m_thickInterpolation; }
    void setThicknessInterpolation(int way);
    bool pencilEditorOpacity() const { return m_opacityMode; }
    void setShowGuides(bool on)
    {
        if (m_showGuides == on)
            return;
        m_showGuides = on;
        emit showGuidesChanged(on);
        update();
    }
    // View > Alignment Guides.  `which` is "horizontal" or "vertical".
    void onActionShowGuides(bool on) { setShowGuides(on); }
    void onActionLockGuides(bool on) { m_guidesLocked = on; }
    void onActionClearGuides();
    void onActionNewGuide(QString const& which);
    void onActionCreateContourStrokes();
    void onActionRemoveContourStrokes();
    void onActionRemoveExtraStrokes();
    // The Select tool: a click on something picks everything of its colour.
    void setSelectByColour(bool on) { m_selectByColour = on; }
    void setSnapAlign(bool on) { m_snapAlign = on; }
    void setUsePreview(bool on)
    {
        m_usePreview = on;
        update();
    }
    // Points placed and shapes drawn go to the crossings of the grid when they come near one.
    void onActionSnapToGrid(bool on) { m_snapGrid = on; }
    // Move and turn snapping: what is dragged lands on a grid of so many units, and turns by so many degrees.
    void setMoveSnap(bool on);
    void setMoveSnapStep(double units);
    void setAngleSnap(bool on);
    void setAngleSnapStep(double degrees);
    bool moveSnap() const { return m_moveSnap; }
    double moveSnapStep() const { return m_moveSnapStep; }
    bool angleSnap() const { return m_angleSnap; }
    double angleSnapStep() const { return m_angleSnapStep; }
    void onActionAnimateCurrentFrame()
    {
        m_animate = true;
        m_animateRange = false;
        emit animateChanged(true);
    }
    void onActionAnimateOff()
    {
        m_animate = false;
        m_animateRange = false;
        emit animateChanged(false);
    }
    void onActionAnimateOnionRange()
    {
        m_animate = false;
        m_animateRange = true;
        emit animateChanged(false);
    }
    bool animatesOnionRange() const { return m_animateRange; }
    bool animatesCurrentFrame() const { return m_animate; }
    QPointF sceneAtWidget(QPointF widgetPos) const { return toScene(widgetPos); }
    // Each thing selected (a group counts as one) goes to a layer of its own, attached to this one.
    void onActionDistributeToLayers();
    void onActionUngroupArtwork();
    // The selected lines with their wobbles evened out; and with the points they can do without taken out.
    void onActionSmooth();
    void onActionReducePoints();
    // The other sheet of the drawing; one by name; and both shown, or only the one worked on.
    void onActionLockInTime();
    void onActionRemoveControlPoint();
    void onActionSwitchArt() { setArt(m_art == LineArt ? ColourArt : LineArt); }
    void onActionSetLineArt() { setArt(LineArt); }
    void onActionSetColourArt() { setArt(ColourArt); }
    void onActionSetOverlayArt() { setArt(OverlayArt); }
    void onActionSetUnderlayArt() { setArt(UnderlayArt); }
    void onActionPreviewAllArt(bool on);
    // On what is selected with the Select tool.
    void onActionFlipHorizontal();
    void onActionFlipVertical();
    void onActionRotate90CW();
    void onActionRotate90CCW();
    void onActionBringToFront();
    void onActionSendToBack();
    void onActionBringForward();
    void onActionSendBackward();
    void onActionRotate180();
    // Everything in the drawing of the colour in hand; and what is not selected in place of what is.
    void onActionSelectWithCurrentColour();
    // Every line of the drawing drawn with the pencil texture in hand.
    void onActionSelectWithCurrentTexture();
    // The selected lines: how much of their texture shows; and their thickness, texture and all in one window.
    void onActionAdjustLineTextureOpacity();
    void onActionPencilLineProperties();
    // Textures of your own: one from a picture, one put together here, and the one in hand thrown away.
    void onActionImportTexture();
    // Import Brushes to Vector Brush / Pencil: a Photoshop brush file's tips kept as textures, the first one in hand.
    void onActionImportBrushTextures();
    void onActionNewTexture();
    void onActionDeleteTexture();
    void onActionRenameTexture();
    void onActionExportTexture();
    void takeUpTexture(int id);
    void onActionInvertSelection();
    void onActionShowStrokes(bool on);
    void onActionShowStrokesWash(bool on);
    void onActionConvertBrushToPencil();
    void onActionConvertPencilToBrush();
    void onActionBreakApartText();
    void onActionRemoveDirt();
    void onActionRemoveHair();
    void onActionRemoveArtInside();
    void onActionRemoveArtOutside();
    void onActionSelectionArt(QString const& how);
    void onActionRespectProtected(bool on);
    // V2 stage 9: Auto Gap Closing (off, small, medium, large), Paint and Remove Line Texture, pencil textures set and taken.
    void onActionAutoGap(QString const& size);
    void onShowAutoGapMenu(QMenu* menu);
    void onActionPaintOverTexture(bool on);
    void onActionSetPencilTexture();
    void onActionSetPencilTextureAll();
    // Set Pencil Template: the Pencil's thickness stencil (Tool Properties) given to the selected lines; On All Drawings: to
    // every pencil line of every drawing of the layer.
    void onActionSetPencilTemplate();
    void onActionSetPencilTemplateAll();
    void onActionPencilTextureNone();
    void onActionPencilTextureEyedropper();
    void onActionCloseGaps();
    void onActionStrokesToPencil();
    void onActionCreateStamp();
    void onActionCreateDrawingFromSelection();
    void onActionAutoMatte();
    void onActionProportionGrid(bool on);
    void onActionHighlightColour(bool on);

signals:
    void snapshotChanged();
    void snapSettingsChanged();
    // The Render View rendered a frame in full (for Auto Render Write), or what it shows went out of date or back.
    void frameRendered(int frame, QImage const& image);
    void renderStateChanged();
    // A setting of the tool in hand changed by a command (Tool Properties shows it again).
    void toolSettingsChanged();
    void selectionChanged();
    // The layer or the frame worked on changed (setCurrentCell).
    void currentCellChanged();
    // The textures there are to choose from have changed, or the one in hand has.
    void texturesChanged();
    void toolChanged(int tool);
    void textEntryOpened();
    // Where the pointer is over the view, in the scene (pixels from its top left corner).
    void pointerMoved(QPointF scenePos);
    // The transform tool was pressed on the artwork of another layer.
    void layerPicked(int layer);
    void transformLayersChanged(QVector<int> const& layers);
    void colourPicked(int swatch, QColor const& colour);
    // A point was picked with the Contour Editor, or none is any more (-1).
    void pointPicked(int thicknessPercent);
    // The view is closer or further than it was.
    void zoomChanged();
    void viewHiddenChanged();
    void showControlChanged(bool on);
    void planningControlsChanged();
    void artChanged(int art);
    void drawingViewChanged(bool on);
    void controlPointPicked(int key, int control);
    void selectBothArtsChanged(bool on);
    // A template dragged out of the Library was let go over the view.
    void templateDropped(QString const& path);
    // Pictures dragged in from outside, let go at `scenePos` (in the scene).
    void filesDropped(QStringList const& files, QPointF scenePos);
    void lassoChanged(bool on);
    void showGuidesChanged(bool on);
    // The Text tool was pressed on words: this is the font they are in.
    void textFontPicked(QFont const& font);
    void textLayoutPicked(int align, int spacingPercent, int kerningPercent);
    void textIndentPicked(int units);
    void animateChanged(bool on);
    // Onion skin is on or off, or shows more or fewer drawings, or fainter ones.
    void onionChanged();
    // Another layer or frame: the morphing the Morphing tool works on may be another.
    void morphHereChanged();
    // Something the user should know (shown in the status bar).
    void message(QString const& text);
    // An actual pen-down attempt was rejected by the current layer.
    void drawingInputRejected(QString const& reason);
    // Peg Selection Mode and Element Mode (one turns the other off), for the menus to show.
    void selectionModesChanged(bool pegSelection, bool elementMode);
    void permanentSelectionChanged(bool on);
    // The gap closed by the paint tools changed (from the Auto Gap Closing menu); a pencil texture taken by the eyedropper.
    void closeGapChanged(double size);
    void lineTextureTaken(int texture);
    // The Pencil Editor picked a thickness point: how it goes on to the next.
    void thicknessPointPicked(int interpolation);
    void stampsChanged();

protected:
    void setFramePresentation(double fitMargin, QColor const& edge, bool drawingLabel);
    void setFrameZoomFloor(double zoom) { m_fitZoomFloor = m_zoomMin = zoom; }
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    bool event(QEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;
    void tabletEvent(QTabletEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void keyReleaseEvent(QKeyEvent*) override;
    virtual QColor unlinkedStrokeColour() const { return Qt::black; }

private:
    void pasteWithPlacement(bool inPlace);
    // The colours of pasted artwork this scene lacks, recovered or unlinked (a macro is left open when any): theirs -> here.
    QHash<int, int> recoverPastedColours(Drawing const& placed);
    // The lines just inked put over or under the others (Ink tool properties); m_inkedNow follows them.
    void finishInk(Drawing& art, int order);
    // A colour taken by the Dropper: told, and (not sticky) the tool before it back.
    void tookColour(int swatch, QColor const& colour);
    // The Pencil Texture Eyedropper: the texture of the pencil line clicked taken into hand.
    bool takeTextureAt(QPointF widgetPos);
    void settingChanged() override { update(); }
    // One effect of a layer done to its picture (part of paintLayerDrawing).
    static void applyLayerEffect(QImage& image, int i, LayerEffectSpace const& space);

    // From the picture (what the camera sees) to the widget: the zoom and pan of the view.
    QTransform cameraViewTransform() const;
    // From the scene to the widget: through the camera of the scene, then the above.
    QTransform viewTransform() const;
    QPointF toScene(QPointF widgetPos) const;
    // The same change in the other layers the Select tool applies to (synced, or visible), in each one's own coordinates.
    void alsoInOtherLayers(QRectF const& region, QTransform const* transform, QString const& text);
    QTransform worldOf(int layer, int frame) const;
    // What is being dragged, for the scene to work with in place of what it has stored.
    PoseOverride dragged() const;
    // The same while a picture of the view is made: worked out once for all of it (nothing dragged: none).
    bool m_painting = false;
    PoseOverride const* m_paintedDrag = nullptr;
    template <typename Ask> auto withDragged(Ask ask) const
    {
        if (m_painting)
            return ask(m_paintedDrag);
        PoseOverride const over = dragged();
        return ask(over.layer >= 0 ? &over : nullptr);
    }
    QTransform parentSeen() const;
    // From the coordinates of the current layer to those of the widget.
    QTransform layerViewTransform() const;
    // Where the pointer is in the coordinates of the current layer: what the drawing tools use.
    QPointF toLayer(QPointF widgetPos) const;
    bool posing() const { return m_drag == DragPoseSkew || m_drag == DragPoseMove || m_drag == DragPoseScale || m_drag == DragPoseRotate || m_drag == DragBone || m_drag == DragIK || m_drag == DragWarp || m_drag == DragPoseTurn || m_drag == DragHandlePose; }
    // The point deformer's points (the place in widget pixels of each, as given), and the one at `widgetPos` (-1: none).
    int handleAt(QVector<QPointF> const& points, QPointF widgetPos) const;
    void paintHandles(QPainter& painter, PointDeformer const& d, QVector<QPointF> const& points, int picked);
    // The pose of a layer on a frame, with the one being dragged in place of the stored one.
    Pose poseOf(int layer, int frame) const;
    Drawing shown(int layer, int frame, Drawing const& drawing) const;
    bool showsRest(int layer) const;
    void riggingDown(QPointF widgetPos, QPointF p, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    // The chain weights are painted for, in the layer's own coordinates: its own bones, or the Game Bones it bends on.
    QVector<QPointF> weightJoints() const;
    // The point or handle of a deformer under the pointer (its place in Layer::warp), or -1.
    int warpAt(QVector<QPointF> const& points, QPointF widgetPos) const;
    // The deformer at rest with the point being dragged by the Rigging tool where the pointer has it.
    QVector<QPointF> warpRestDragged() const;
    void paintWarp(QPainter& painter, QVector<QPointF> const& points, bool closed, int picked);
    void paintGridLines(QPainter& painter, QRectF const& frameRect) const;
    void ikDown(QPointF widgetPos);
    // The IK tool on rigid bones: the bone in hand and those it hangs on turn so that its tip follows the pointer.
    void boneIkMove(QPointF widgetPos);
    void paintBones(QPainter& painter, QVector<QPointF> const& joints, int picked);
    QRectF subjectBounds() const;
    // The topmost visible drawing layer with artwork under the point, or -1.
    int layerUnder(QPointF scenePos) const;
    void transformDown(QPointF widgetPos, Qt::KeyboardModifiers modifiers);
    QRectF layerBounds(int layer) const;   // its artwork and that hung under it, in its own space; null with none
    QPointF transformKnob(QRectF const& bounds, QTransform const& toWidget) const;
    QVector<QPair<int, Pose>> posedOthers() const;
    bool penUpLayerPick();
    void drawingPivotDown(QPointF widgetPos);
    void paintDrawingPivot(QPainter& painter);
    void paintDrawingLabel(QPainter& painter);
    void paintDeformationMesh(QPainter& painter);
    // The line, rectangle or ellipse from where the drag began to `p`.
    void updateShape(QPointF p, Qt::KeyboardModifiers modifiers);
    void contourDown(QPointF p, Qt::KeyboardModifiers modifiers);
    void paintContourAids(QPainter& painter);
    void paintMarquee(QPainter& painter);
    void paintView();
    // Its parts: the frame's edge, grids, guides and each tool's aids (true when nothing more is to be painted), then the selection's.
    // In the Camera view a compositing group is put together as one picture - unless what is worked on is inside it, so that
    // drawing and moving there are seen as they happen.  And the outermost such group a layer is painted with (-1: none).
    bool compositedLive(int group) const;
    int liveGroupOf(int layer) const;
    void paintViewLayer(QPainter& painter, int l, QRectF const& frameRect, QTransform const& view, bool transforming, bool erasing,
                        std::function<void(int)> const& onionsOf, QSet<int> const& liveSoloScope);
    void paintLockedOutline(QPainter& painter, int layer, Drawing const& drawing) const;
    bool paintViewAids(QPainter& painter, QRectF const& frameRect, QTransform const& view);
    void paintRegistrationGuide(QPainter& painter, QRectF const& frameRect) const;
    void paintSelectionAids(QPainter& painter);
    void paintMoveGrid(QPainter& painter);     // the move grid, while a drag snaps to it
    bool snapsWhileDragging() const;           // Ctrl pressed or let go: the drag is done again at once
    bool contourValid() const;
    void paintTransformAids(QPainter& painter);
    void penDown(QPointF widgetPos, float pressure, bool panning, Qt::KeyboardModifiers modifiers);
    void penDownTool(QPointF widgetPos, float pressure, bool panning, Qt::KeyboardModifiers modifiers);
    void closeMorphMacro();
    bool canEditDrawing() const;
    void cancelInput();
    void penMove(QPointF widgetPos, float pressure, Qt::KeyboardModifiers modifiers);
    void penUp();
    void updateCursor();
    void zoomToolDown(QPointF widgetPos, Qt::KeyboardModifiers modifiers);
    void zoomToolMove(QPointF widgetPos);
    void zoomToolUp();
    void traceDown(QPointF widgetPos, Qt::KeyboardModifiers modifiers);
    void traceMove(QPointF widgetPos);
    void traceUp();
    void paintDesk(QPainter& painter, QTransform const& view) const;
    void paintTraceBox(QPainter& painter, QTransform const& view) const;
    QCursor toolCursor() const;
    void onDocumentChanged();

    // The whole drawing shown in the current cell (both sheets), or null.
    Drawing const* realDrawing() const;
    // The Contour Editor works on the points as this frame has them moved (Animate Points, with Animate on).
    bool pointAnimating() const;
    bool pointsPosed() const;
    void keepWholeDrawing(Drawing const& drawing, QString const& text);
    // A drawing of a layer as the current frame is worked on: with its moved points when they are being animated.
    Drawing const& layerDrawing(int layer, int index) const;
    void commitPointMoves(Drawing const& whole, QString const& text);
    Drawing const* pointViewOf(Drawing const& rest, int index) const;
    // What a drag on the current drawing shows: the paint following its lines (as the keyframe will have it, while points are animated).
    Drawing followedPreview() const;
    Drawing const* currentDrawing() const;
    Drawing selectionDrawing() const;
    // The whole drawing with the sheet worked on replaced by `art`.
    Drawing withArt(Drawing const& art) const;
    // Artwork taken out of the current drawing, each thing on the art layer it was on.
    Drawing onOwnSheets(Drawing const& art) const;
    void addStrokeToArt(Stroke const& stroke);
    // What the pen drew, as the tool in hand keeps it: a brush shape, or a line.
    void commitPenStroke(Stroke const& stroke, double tolerance);
    void paintIntoBitmap(std::function<void(QPainter&)> const& paint, QString const& text, QRectF reach = QRectF());
    // Rubs `rubbed` out of the pixels of the drawing's pictures (those kept in the scene); true when one was reached.
    bool erasePictures(Drawing& art, QVector<QPolygonF> const& rubbed) const;
    // With a Symmetry guide in use: the turn-over about its axis, for what is on the layer.
    bool symmetry(QTransform* mirror) const;
    QVector<QTransform> symmetries() const;
    // Keeps a line drawn - and, with a Symmetry guide in use, its twin on the other side, as one step.
    void keepStroke(Stroke const& stroke, bool fromPen, double tolerance = 0.0);
    void eraseArtAt(QPointF p, double radius);
    // The current drawing with the transform being dragged applied to the selection.
    Drawing previewDrawing() const;
    void commitDrawing(Drawing const& drawing, QString const& text, QTransform const& selection = {}, bool keepWidth = false);

    void paintAt(QPointF scenePos);
    bool fillBitmapAt(QPointF p, bool clear);
    int liftedPieceAt(QPointF p) const;
    // The tip pressed along the stroke (its size `share` of the stroke's thickness at each place), in `brush`.
    void stampTip(QPainter& onto, Stroke const& stroke, double share, QBrush const& brush) const;
    void stampDabs(QPainter& onto, QVector<StrokePoint> const& run, Dabs const& dabs, QBrush const& brush, QImage const& picture) const;
    QRectF selectionBounds() const;
    QPointF handlePos(Handle handle, QRectF const& bounds) const;  // in scene coordinates
    Handle handleAt(QPointF widgetPos) const;
    // Selects (or with `toggle`, flips) the item under the point; false when there is none.
    bool selectAt(QPointF scenePos, bool toggle);
    void selectInRect(QRectF const& rect, bool add);

    Document* m_document;
    // A line that fades along its length, painted: solid into a picture of its own, then made fainter there.
    static void paintFadingStroke(QPainter& painter, Stroke const& stroke, QBrush const& color);
    // After a line is drawn: the invisible stroke that closes it, and its joining to a line it was built on.
    void finishDrawnLine(double reach);
    // A painted area under `line`, the shape it goes round (one step to undo with what is drawn after it).
    void fillUnder(Stroke& line);
    void mergeSelectedLines(bool bridge, QString const& text);
    // A line turned end for end (its handles with it); a line of straight pieces made a curve with straight runs.
    static Stroke reversedLine(Stroke line);
    // A line with the look of `look` and the course and thickness of `before` (to have more joined on after it).
    static Stroke startedFrom(Stroke const& look, Stroke const& before);
    static void makeCurve(Stroke& line);
    QPointF pointMagnet(QPointF p) const;
    QVector<QPair<int, int>> sharedPoints(Drawing const& d) const;
    QVector<QPair<int, int>> stackedPoints(Drawing const& d) const;
    // Where a handle of one of them is in the view (null: it has none that way).
    QPointF stackedHandleKnob(Drawing const& d, int stroke, int point, int handle) const;
    // The line and point whose handle is in hand.
    Stroke* handleLine(Drawing& d, int& point) const;
    bool joinDroppedEnd(Drawing& edited);
    bool jointDroppedPoint(Drawing& edited);
    // Two joints made one (the points of `from` join `into`).
    static void mergeJoints(Drawing& drawing, int into, int from);
    void bendLine(QPointF at);
    void keepShape();
    void retextureSelectedFills(QString const& text, bool kindToo);
    // Whether the tool in hand draws lines that take the pencil texture (the brush and the Stroke tool do not).
    void textureNewLine(Stroke& stroke) const;
    template <class Change> void restyleSelection(QString const& text, Change change);

    void scaleSelectionThickness(double factor, double set, QString const& text);
    // The Contour Editor's copied points (in the drawing's coordinates), for Paste to add after the picked one.
    static QVector<StrokePoint> s_pointClipboard;
    void paintGrid(QPainter& painter, QRectF const& frameRect) const;
    void stepSelection(int direction);

    // penUp's parts, one for each kind of drag: true when the pen's work is all done there.
    bool penUpTool(Drag drag);
    bool penUpDraw(Drag drag);
    bool penUpShape(Drag drag);
    bool penUpSegment(Drag drag);
    bool penUpContourBox(Drag drag);
    bool penUpPoint(Drag drag);
    bool penUpBothHandles(Drag drag);
    bool penUpHandle(Drag drag);
    bool penUpPaint(Drag drag);
    bool penUpPointMarquee(Drag drag);
    bool penUpMarquee(Drag drag);
    bool penUpWeights(Drag drag);
    bool penUpJoint(Drag drag);
    bool penUpWarpRest(Drag drag);
    bool penUpPose(Drag drag);
    bool penUpPivot(Drag drag);
    bool penUpQuad(Drag drag);
    bool penUpSelection(Drag drag);
    void pickColourAt(QPointF widgetPos);
    void paintOnion(QPainter& painter, Scene const& scene, Drawing const& drawing, double opacity, QColor const& tint, double wash = 1.0) const;
    // What a symbol shows on one of its frames, painted where the painter stands (the sheet of the layer that shows it).
    static void paintSymbol(QPainter& painter, Scene const& scene, int symbolId, int frame);
    // A group that puts what it holds together (Scene::compositesGroup): its layers painted, the painter set as for the group.
    static void paintGroup(QPainter& painter, Scene const& scene, int group, int frame, QSet<int> const* groupScope);
    // One layer of a frame painted as paintFrame paints it (a compositing group as one picture).
    static void paintPlainLayer(QPainter& painter, Scene const& scene, int layer, int frame, QTransform const& sceneToDevice,
                                QTransform const& frameToDevice, QSet<int> const* groupScope = nullptr);
    static void paintLayerDrawingScoped(QPainter& painter, Scene const& scene, int layer, int frame, Drawing const& drawing, double opacity,
                                       QTransform const& sceneToDevice, bool everySheet, bool cameraClipping, QSet<int> const* groupScope);
    void alsoInOtherDrawings(QRectF const& region, QTransform const* transform, QString const& text, QSet<int> const* only = nullptr);
    void paintBoneLayers(QPainter& painter);
    void paintQuadAids(QPainter& painter);
    void beginText(QPointF widgetPos, QPointF layerPos, QString const& words = QString(), int editedFill = -1);
    void endText(bool keep);
    std::optional<TextArtwork> makeTextArtwork(QPointF layerPos, QString const& text) const;
    void transformSelection(QTransform const& about, QString const& text);
    void repositionOthers(QTransform const& done, QString const& text);
    void arrangeSelection(bool front);

    QVector<int> drawingShape() const;
    // Gridded: move snapping is on for this drag - onto the move grid (and the other art only with Snap and Align on).
    QPointF aligned(QPointF by, bool gridded = false);
    QPointF alignedCorner(QPointF corner, bool gridded = false);     // the same for the corner a selection is scaled by
    bool aligns() const;
    // Paint made inside these lines (paint bucket, auto fill), and the lines round this paint: moved as one shape.
    QVector<int> paintHeldBy(Drawing const& d, QVector<int> const& lines) const;
    QVector<int> linesRound(Drawing const& d, QVector<int> const& fills) const;
    void bringShapesAlong();
    QVector<QRectF> alignTargets() const;
    int lineGuideAt(QPointF widgetPos) const;
    Scene::Guide const* drawingGuide() const;
    // The rectangle or ellipse from a to p (on the layer) set out along the guide; false when there is no guide for it.
    bool guidedShape(QPointF a, QPointF p);
    bool guideTool() const;
    QPointF toFrame(QPointF widgetPos) const;
    int guideHandleAt(QPointF widgetPos) const;
    void beginGuidedStroke(QPointF widgetPos);
    QPointF guided(QPointF widgetPos);
    // For a straight line from `fromWidget`: where it ends, kept to the way of the guide nearest to it.
    QPointF guidedFrom(QPointF fromWidget, QPointF widgetPos) const;
    void paintGuide(QPainter& painter);
    void paintMotionPath(QPainter& painter);
    QPointF snapped(QPointF p) const;
    bool moveSnapNow(Qt::KeyboardModifiers modifiers) const { return m_moveSnap != bool(modifiers & Qt::ControlModifier); }
    bool angleSnapNow(Qt::KeyboardModifiers modifiers) const { return m_angleSnap != bool(modifiers & Qt::ControlModifier); }
    // On the move grid (in the coordinates given), when snapping is on for this drag.
    QPointF onMoveGrid(QPointF p, Qt::KeyboardModifiers modifiers) const;
    double onMoveGrid(double v) const;
    double onAngleStep(double degrees, Qt::KeyboardModifiers modifiers) const;
    void selectInside(std::function<bool(QPointF)> const& inside, bool add);
    // The Cutter: what lies inside the shape is cut loose from what lies outside, and selected.
    void cutInside(QPolygonF const& shape);
    // The paint bucket dragged: every line and painted area with a point inside is painted (or unpainted).
    void paintInside(std::function<bool(QPointF)> const& inside, QRectF const& reach);

    void keepStamp(QVector<Drawing> const& drawings);
    Drawing stampNow() const;
    void stampAt(QPointF p);
    // The Line tool and the Polyline: the thickness stencil laid on the line drawn, as its thickness along it.
    void stencilLine(Stroke& line) const;
    void thicknessPointDown(QPointF p, Qt::KeyboardModifiers modifiers);
    void thicknessDown(QPointF p, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void inkAt(QPointF p);
    friend class ToolHandler;
    ToolHandler* handler() const;       // of the tool in hand (null: the Camera view does it)
    void repaintTo(QPointF p, double tolerance);
    void smoothAt(QPointF p);
    void retouchAt(QPointF p, int mode);
    QVector<QPointF> selectionEnvelope() const;
    bool envelopeDown(QPointF widgetPos);
    void envelopeMove(QPointF p);
    // The Morphing tool.  The morphings that have a key drawing on this frame: which, and whether it is their second.
    QVector<QPair<int, bool>> morphsHere() const;
    void hintDown(QPointF widgetPos, QPointF p, Qt::KeyboardModifiers modifiers);
    void hintUp();
    void paintMorphHints(QPainter& painter);
    void paintScanInfo(QPainter& painter);
public:
    // Where a point of that outline is in the view (a null point when there is none): to take hold of it.
    QPointF envelopePointInView(int point) const;
    // A handle of the point of the outline pressed last (the one before it, or the one after); null when none shows.
    QPointF envelopeHandleInView(bool after) const;
private:
    QPointF endMagnet(QPointF p) const;
    bool keepJoined(Stroke const& line);
    Drawing followLines(Drawing whole, Drawing const* before, bool quick = false, QVector<DrawingObjects::Ref> const& carried = {},
                        Layer const* transformLayer = nullptr) const;
    Drawing followedSelection(Drawing const& art, QTransform const& transform, bool keepWidth, bool quick = false) const;
    DrawingObjects::Ref paintLine(Drawing const& drawing, int sheet, Fill const& fill) const;
    bool startBend(Stroke const& line, QPointF p, Qt::KeyboardModifiers modifiers);     // a press on a curve: bent if dragged
    // Auto-Create Colour Art for a line kept by a shape tool or the Polyline: its twin, with no thickness, in the colour art.
    void colourArtTwin(Stroke const& line);
    QTransform contourBoxTransform() const;     // what the drag does to the points picked
    // Cuts what the eraser passed over (the line `m_stroke`, as thick as the eraser) out of the drawing.
    void cutWithEraser();
    void eraseStretch(int from);    // cuts the eraser's way from that point on out of m_eraseArt
    bool gradientValid() const;
    void gradientDown(QPointF widgetPos, QPointF p);
    void paintGradientAids(QPainter& painter);
    // The curve the Contour Editor is working on, in a drawing; null when there is none.
    Stroke const* contourLine(Drawing const& drawing) const;
    Stroke* contourLine(Drawing& drawing) const;
    // After that curve was changed: a brush shape draws its outline out again.
    void contourEdited(Drawing& drawing) const;
    // Alt-pressed on a point: whether the pen has gone far enough from it to pull its handles out (or only clicked).
    bool pulledHandles() const { return std::hypot(m_dragNow.x() - m_dragStart.x(), m_dragNow.y() - m_dragStart.y()) * m_zoom > 3.0; }

};
