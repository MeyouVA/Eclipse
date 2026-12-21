// Eclipse - the document model.
//
// A scene is a stack of layers over a number of frames.  Each layer owns its drawings and
// an exposure sheet: for every frame, which drawing is shown (or none).  A drawing held
// over several frames is simply the same index repeated, as on a paper exposure sheet.
#pragma once

#include "model/scene/FunctionColumn.h"
#include "model/scene/NodeGraph.h"
#include "model/scene/Storyboard.h"

#include <QHash>
#include <QJsonValue>
#include <QJsonObject>
#include <QSet>

namespace Cms {
class Transform;
}

class Scene {
public:
    Scene();

    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    QJsonObject uiState;
    // Marks on the ruler of the Timeline: a name over a frame or a run of frames.
    struct Marker {
        int frame = 0;
        int length = 1;
        QString name;
        QColor color = QColor(60, 190, 205);
        QString note;       // what there is to remember about it
        bool operator==(Marker const&) const = default;
    };
    QVector<Marker> markers;    // sorted by frame
    // Brackets drawn down a column of the Xsheet over a run of frames (by layer id); black, white or grey.
    struct SheetMarker {
        int layer = 0;
        int frame = 0;
        int length = 1;
        enum Colour { Black, White, Grey };
        int colour = Black;
        bool operator==(SheetMarker const&) const = default;
    };
    QVector<SheetMarker> sheetMarkers;
    // Tempo lines across the Xsheet: one every so many frames (a beat), a stronger one every so many beats (a bar); 0: none.
    int framesPerBeat = 0;
    int beatsPerBar = 0;
    int tempoStart = 0;
    // Toggle Solo Mode: off, the solo layers are not singled out (their switches are kept).
    bool soloMode = true;
    // Scene Settings > Colour: off, colours are taken as they are; on, as colours of `workingSpace`, where layers are put together.
    bool colourManaged = false;
    QString workingSpace = QStringLiteral("sRGB");
    QString textureSpace = QStringLiteral("sRGB");     // texture swatches are read in it, then put in the working space
    int bitmapResolution = 100;                        // Texture Pixel Density a layer made bitmap starts with (per cent)
    bool palettesInSrgb = true;                        // palette colours (and painted bitmaps) are sRGB, put in the working space; off: taken as working-space colours
    struct Controller {
        struct State {
            QString name;
            QVector<Pose> poses;        // one per layer of the controller
            QVector<int> drawings;      // the drawing each shows (its place in the layer), or -1: left as it is
            QPointF at;                 // a 2D point controller: where the state lies on its pad (0..1 across and down)
            bool operator==(State const&) const = default;
        };
        int id = 0;
        QString name;
        QVector<int> layers;            // the ids of the layers
        QVector<State> states;
        double value = 0.0;             // where its slider was last left (0: the first state, 1 the second ...)
        bool point = false;
        QPointF where{0.5, 0.5};
        QVector<double> weightsAt(QPointF spot) const;
        QMap<int, double> keys;
        QMap<int, QPointF> pointKeys;
        // Blend Type: the states' poses by their weights shared out (Normalize Weights), or the strongest alone (Highest Weight).
        enum BlendType { NormalizeWeights, HighestWeight };
        int blend = NormalizeWeights;
        // Interpolation Type between two states of a slider: straight, or easing in and out of each.
        enum Interpolation { Linear, Smooth };
        int interpolation = Linear;
        // Grid 2D: the pad's states on a grid (Grid Count X by Y), the point between four of them blending them straight.
        bool grid = false;
        int gridX = 3, gridY = 3;
        // Slider Timeline: the slider takes the layers to a frame of their own animation, from `timelineStart` over
        // `timelineLength` frames, instead of to states.
        bool timeline = false;
        int timelineStart = 0, timelineLength = 24;
        // Default Value: where Reset puts the slider (or the point).
        double defaultValue = 0.0;
        QPointF defaultWhere{0.5, 0.5};
        // In the Camera view: its name's colour, background, size and place (beside or above), a box behind it, and when it
        // shows (always, or only when one of its layers - or the Selection Override layer - is the current one).
        QColor textColour = QColor(230, 230, 230), textBackground = QColor(40, 40, 40, 180);
        int textSize = 9;
        bool textAbove = false;
        bool backgroundBox = true;
        bool constantSize = true;
        int padSize = 130;
        // Show Controls Mode: always, only when one of its layers (or the Selection Override layer) is the current one, or never.
        enum Visibility { Always, BasedOnSelection, Never };
        int visibility = Always;
        // A Master Controller: its controls are made by its own script (JavaScript), which puts sliders, points, lines, check
        // boxes and labels in the Camera view that set the attributes it names. `data` is what the script keeps for itself
        // between runs (Set data); `onLoad`: its script's onLoad() is run when the scene is opened.
        bool master = false;
        QString script;
        QString data;
        bool onLoad = false;
        int selectionOverride = 0;      // a layer id (0: its own layers)
        // The weights of the states on a 2D point's pad, as the blend type and grid have them.
        QVector<double> blendedWeights(QPointF spot) const;
        double valueAt(int frame) const;
        QPointF whereAt(int frame) const;
        bool operator==(Controller const&) const = default;
    };
    QVector<Controller> controllers;
    // The node graph, once wired by hand (empty: the layers stack as they are).
    NodeGraph graph;
    // The Node View's backdrops while the layers stack as they are (a graph wired by hand keeps its own).
    QVector<Backdrop> backdrops;
    NodeGraph graphFromLayers() const;
    void graphLayerAdded(int layer);
    void graphLayerRemoved(int layerId);
    struct Write {
        QString name;
        bool movie = false;         // a movie file (its kind by its extension); otherwise images
        QString path;               // the folder of the images, or the movie file
        QString format = QStringLiteral("png");     // of the images
        int percent = 100;          // of the scene's size
        bool enabled = true;
        bool layers = false;        // a multi-layer write: in a layered format, each layer of drawings apart too
        QString colourSpace;        // what the files are written in (empty: the working space; for EXR, the scene's linear space)
        bool keepFrames = false;    // a movie: its frames kept as images too, in a folder beside it
        bool audio = false;
        int codec = -1;
        QString framesFormat;
        bool operator==(Write const&) const = default;
    };
    QVector<Write> writes;
    struct Guide {
        bool vertical = false;      // a Line: runs down the picture, at an x; else across it, at a y
        double at = 0.0;
        enum Kind { Line, Ruler, SquareGrid, Isometric, OnePoint, TwoPoint, ThreePoint, Symmetry, FourPoint, FivePoint };
        static constexpr Kind kLastKind = FivePoint;
        Kind kind = Line;
        QVector<QPointF> points;
        QString name;           // a name of its own; without one it goes by its kind
        bool operator==(Guide const&) const = default;
    };
    QVector<Guide> guides;
    static QString guideName(Guide::Kind kind);
    // A guide as it is kept in files (the scene's and guide files), and back.
    static QJsonValue guideToJson(Guide const& guide);
    static bool guideFromJson(QJsonValue const& value, Guide* guide);
    // A guide of a kind, set out to suit the size of this scene.
    Guide makeGuide(Guide::Kind kind) const;
    // The ways a line may run from a place (each of length one; a line runs either way along it).
    static QVector<QPointF> guideDirections(Guide const& guide, QPointF at);
    static bool guideArc(Guide const& guide, QPointF at, int way, QPointF* centre, double* radius);
    static QVector<QPointF> guideVanishingPoints(Guide const& guide);
    // Which of those is nearest to the way the pen has gone (-1: there are none) ...
    static int nearestGuideDirection(QVector<QPointF> const& ways, QPointF drag);
    // ... and the place on the line from `from` running `way` that is nearest to `to`.
    static QPointF alongGuide(QPointF from, QPointF to, QPointF way);
    // Names and values kept with the scene.
    QVector<QPair<QString, QString>> metadata;
    // Its storyboard: shots, panels and their captions (empty: none).
    Storyboard storyboard;
    // The pictures of the Reference view: the files they are read from.
    QStringList references;
    // The Desk: drawings kept at hand to trace from (Shift and Trace), by layer id and drawing.
    struct DeskItem {
        int layer = 0;
        int drawing = 0;
        bool shown = true;
        bool operator==(DeskItem const&) const = default;
    };
    QVector<DeskItem> desk;
    // The marker over `frame`, or -1.
    int markerAt(int frame) const;
    QColor background = Qt::white;
    QVector<Layer> layers;  // index 0 is the back
    // Function columns (the values linked to them: Layer::links) and the id the next one gets.
    QVector<FunctionColumn> functions;
    int nextFunctionId = 1;
    int functionIndex(int id) const;            // -1 when there is no such column
    FunctionColumn const* function(int id) const;
    QString uniqueFunctionName(QString const& base) const;
    QVector<Swatch> palette;
    bool orthographic = false;
    // The camera's angle of view is measured from side to side (horizontal fit) rather than from top to bottom.
    bool fovAcross = false;
    // Saving: scene files written packed (zlib), smaller; they are read either way.  (Set from Preferences.)
    static void setCompressFiles(bool on);
    static bool compressFiles();
    double fov = Layer::kDefaultFov;
    QStringList paletteNames = {QStringLiteral("Scene")};
    QStringList paletteLinks;
    QString paletteLink(int which) const { return paletteLinks.value(which); }
    // Whose palette it is: 0 the scene's (every layer's), else the id of the layer (element) it belongs to.
    QVector<int> paletteOwners;
    int paletteOwner(int which) const { return paletteOwners.value(which, 0); }
    // A palette of the scene's list: the scene's own, or one whose layer is gone.
    bool paletteIsScene(int which) const { return paletteOwner(which) == 0 || layerIndex(paletteOwner(which)) < 0; }
    // The colours of a palette, in order (their ids).
    QVector<int> paletteSwatches(int which) const;
    // A palette taken to another place in the list; and one taken out (its colours with it: what used them keeps their values).
    void movePalette(int from, int to);
    void dropPalette(int which);
    // The ids of the colours that something is drawn or painted with.
    QSet<int> usedSwatches() const;
    // Optimize Template: drawings no frame shows taken out of every layer (and those inside symbols), and palettes nothing
    // uses or refers to; what is shown is not changed.  How many drawings and palettes went.
    QPair<int, int> optimizeForTemplate();
    // The files outside the scene file it uses: linked pictures, 3D models, sounds and reference files.
    QStringList externalFiles() const;
    // Each use of a file named in `moved` (old path -> new) made a use of the new one; how many were changed.
    int repointFiles(QHash<QString, QString> const& moved);
    // Each use of a file inside the folder `from` made a use of the same file inside `to`.
    int repointFolder(QString const& from, QString const& to);
    // Pack Files: the files it uses copied into `folder` (a model with its materials and their pictures) and the scene
    // pointed at the copies.  How many files were copied; -1 when one could not be (`error` says which).
    int packFiles(QString const& folder, QString* error = nullptr);
    // The folder a template's packed files go in: beside it, named after it ("Walk.files" for Walk.ecltpl).
    static QString templateFilesFolder(QString const& templatePath);
    // Set Scale Factor: every 3D model drawing made `factor` times as big; how many.  And whether it has any.
    int scaleModels(double factor);
    bool hasModels() const;
    // Every line and area of the given layers (all of them when empty) in colour `from` given colour `to`.  How many.
    int recolour(int from, int to, QVector<int> const& layers = {});
    // The colours a layer is drawn with in place of others, by its palette overrides: original id -> clone id.
    QHash<int, int> overridesOf(int layer) const;
    // When a colour is gone (its id unknown), what is drawn in it is shown in this colour instead of the colour it kept;
    // no colour (the default): it keeps its own (colour recovery).
    static void setReplacementColour(QColor const& colour);
    static QColor replacementColour();
    // Colours the artwork of the scene is linked to that the scene does not have: each made again, from what was
    // drawn with it, in a palette "Recovered Palette".  How many.
    int recoverColours();
    // What becomes of the colours of a template brought in (Preferences > Library).
    enum PasteColours { ReuseColours, CopyPalettes, UpdateColours, NewColours };
    static void setPasteColours(int mode);
    static int pasteColours();
    // Always Create New Drawings (Preferences > Templates): a template pasted onto layers brings its drawings as new ones.
    // Off: a drawing of the same name the layer has already is replaced by the template's.
    static void setPasteNewDrawings(bool on);
    static bool pasteNewDrawings();
    // Copy symbols if they do not exist (Preferences > Templates): a template's symbol the scene has one of the same name of
    // already uses the scene's; off, it always comes as a symbol of its own (renamed when the name is taken).
    static void setPasteSymbolsIfMissing(bool on);
    static bool pasteSymbolsIfMissing();
    // A colour of `piece` (by id) as a colour of this scene, made or found as setPasteColours says; `map` remembers it.
    int takeColour(Scene const& piece, int swatch, QColor const& colour, QHash<int, int>& map);
    QJsonObject paletteJson(int which) const;
    bool takePaletteJson(int which, QJsonObject const& root);
    bool writePaletteFile(int which, QString const& path) const;
    bool readPaletteFile(int which, QString const& path);

    static constexpr int kNoSwatch = -1;
    QColor resolve(int swatch, QColor const& fallback) const;
    // Colour management: the conversions into the working space of palette colours, texture swatches and a layer's pictures (none when it is off).
    Cms::Transform swatchTransform() const;
    Cms::Transform textureTransform() const;
    Cms::Transform pictureTransform(Layer const& layer, bool painted) const;
    // Timing effects (Hold Timing, Retime and their Transformation kinds): the frame a layer's drawing, and its moves, are shown as at.
    void timedFrames(int layer, int frame, int* drawingFrame, int* transformFrame) const;
    // A picture's own colour space put in the working space (the layer's when it has none).
    Cms::Transform pictureTransform(Layer const& layer, Picture const& picture) const;
    // A colour chosen like a palette colour (a colour-card's), as it is in the working space.
    QColor managedColour(QColor const& colour) const;
    // What a file is written in: the write's own colour space, or the working space (for EXR its linear form); empty when colour management is off.
    QString outputSpace(QString const& writeSpace, QString const& format) const;
    Cms::Transform outputTransform(QString const& space, QString* error = nullptr) const;
    // What an area or a line is painted with: its colour, or the gradient of its swatch.
    QBrush brushFor(Fill const& fill) const;
    QBrush brushFor(Stroke const& stroke) const;
    // Where the gradient of an area lies: where it was placed, or across the area.
    void gradientLine(Fill const& fill, QPointF& from, QPointF& to) const;
    void gradientLine(Stroke const& stroke, QPointF& from, QPointF& to) const;
    Swatch const* findSwatch(int id) const;
    // Whether the paint tools are to leave what has this colour alone.
    bool protects(int swatch) const;
    int addSwatch(QString const& name, QColor const& color, int inPalette = 0);

    int frameCount() const { return m_frameCount; }
    void setFrameCount(int count);

    int addLayer(QString const& name, int at = -1, Layer::Kind kind = Layer::DrawingLayer);
    int layerIndex(int id) const;                  // -1 when there is no such layer
    int activeCamera = 0;
    int display = 0;
    // Whether a layer is in what the display shows.
    bool inDisplay(int layer) const;
    // The camera the scene is seen through, or -1: then the scene is seen as it is.
    int cameraIndex() const;
    QVector<int> cameras() const;
    double depthOf(int layer, int frame, PoseOverride const* over = nullptr) const;
    // How far the camera stands from artwork of no depth: from the angle it sees.
    double focalDistance(int frame = 0) const;
    // Whether the layer, or something it hangs under, is turned in space on a frame.
    bool turned(int layer, int frame, PoseOverride const* over = nullptr) const;
    void toSpace(int layer, int frame, QPointF p, double& x, double& y, double& z, PoseOverride const* over = nullptr) const;
    void depthPlane(int layer, int frame, double& a, double& b, double& c) const;
    // Level with the camera or behind it: not seen at all.
    bool behindCamera(int layer, int frame) const;
    // The part of a drawing inside the camera's clipping planes, in drawing coordinates.
    QPolygonF cameraClip(int layer, int frame, QRectF bounds) const;
    QTransform depthTransform(double z, int frame) const;
    // The Layer::CameraAlignment that holds for a layer: its own, else that of the nearest layer it hangs under that has one.
    int cameraAlignmentOf(int layer) const;
    // How much bigger (or smaller) depth makes a layer look through the camera: blurs with a truck factor are scaled by it.
    double truckFactor(int layer, int frame) const;
    // By how much (1: not at all).
    double depthScale(double z, int frame) const;
    QVector<int> drawOrder(int frame) const;
    // From the coordinates of the scene to those of the picture, at a frame.
    QTransform cameraTransform(int frame) const;
    int parentIndex(int layer) const;              // -1 for a layer without parent
    bool isAncestor(int ancestor, int layer) const;
    // Whether the layer is rendered: it is enabled, and so is every group it is in.
    bool enabled(int layer) const;
    // A group layer that puts the layers it holds together into one picture first, for its opacity, blend mode or effects
    // to work on the whole (as a layer that shows a symbol does); and the nearest such group a layer is inside (-1: none).
    bool compositesGroup(int layer, int frame) const;
    // ---- inverse kinematics over the layers (the IK tool on pegs, drawings and bones) ----
    // How it works (Preferences > Animation): iterations and how near is near enough; the chain stops at the first layer
    // more than one chain hangs from (unless all chains are considered); out of reach, tried again nearer by so much; how
    // far past its limits a part may be pushed (0: not at all).
    struct IkOptions {
        int iterations = 24;
        double error = 0.2;
        bool stopAtIntersection = true;
        bool allChains = false;
        double retryIncrement = 0.05;
        double limitWeight = 0.0;
    };
    ECLIPSE_MODEL_API static void setIkOptions(IkOptions const& options);
    ECLIPSE_MODEL_API static IkOptions ikOptions();
    // The parts IK turns when `grabbed` is pulled: it, then those it hangs from, up to a nail or the top.
    QVector<int> ikChain(int grabbed) const;
    // The point `local` of layer `grabbed` (its coordinates) brought towards `target` (the scene's) on `frame`: the chain's
    // poses keyed on that frame (`touched`: which).  Whether it got there.
    bool solveIK(int grabbed, QPointF local, QPointF target, int frame, QVector<int>* touched = nullptr);
    // Apply IK Constraints: the parts that are nailed or hold X or Y kept, over frames `from`+1 .. `to`, where they are on `from`.
    int applyIkConstraints(int from, int to, QVector<int>* touched = nullptr);
    // Bake Transformation onto Constraint: the layer's constraint made Static, holding the transformation of all that it hangs
    // from on `frame` (Bake All Incoming Transformations), or of its immediate parent only.
    Constraint bakedConstraint(int layer, int frame, bool immediateOnly) const;
    // A Points constraint's rest: where its anchors' pivots are on `frame`.
    QVector<QPointF> anchorPlaces(QVector<int> const& anchorIds, int frame) const;
    int compositeGroupOf(int layer, int frame) const;
    // Whether the Camera view shows the layer: it is enabled, and solo if any layer is.
    bool shows(int layer) const;
    // Whether a layer it hangs under is collapsed (the Timeline then leaves it out).
    bool foldedAway(int layer) const;
    bool hasChildren(int layer) const;
    // A copy of the layer just in front of it, under the same parent.  Returns its index.
    int duplicateLayer(int layer);
    // How many layers `layer` hangs under.
    int depth(int layer) const;
    QTransform worldTransform(int layer, int frame, PoseOverride const* over = nullptr) const;
    // The same without what the layer shows being turned or flipped (Layer::turnBeforeAlignment and the flips).
    QTransform spaceTransform(int layer, int frame, PoseOverride const* over = nullptr) const;
    // What a layer shows turned a quarter and flipped about the middle of the frame, in its own space.
    QTransform contentTransform(int layer) const;
    // A custom attribute's value on a frame (from its function column when it follows one); 0 when there is none.
    double customValue(int layer, QString const& name, int frame) const;
    // What a layer turns and scales about on a frame: its own pivot, or the pivot of a drawing (its own, or for a peg, of one hung on it).
    QPointF pivotOf(int layer, int frame) const;
    // The pose of a layer on a frame as the scene has it: its keyframes', with the values its drivers set from other layers.
    Pose poseOf(int layer, int frame, PoseOverride const* over = nullptr) const;
    // The same without depth: where the layer lies on its own plane.
    QTransform flatTransform(int layer, int frame, PoseOverride const* over = nullptr) const;
    // Attaches `layer` to `parent` (-1 to detach).  False when that would make a loop.
    bool setParent(int layer, int parent);
    void removeLayer(int layer);
    QString uniqueLayerName(QString const& base) const;

    // ---- templates: a piece of a scene kept to be used again -----------------------------
    // These layers (and everything attached to them) over the frames `first`..`last`, as a
    // scene of its own: what a template file holds.  A layer that was moved by keyframes
    // outside those frames keeps the pose it had on `first`.
    Scene extract(QVector<int> const& layers, int first, int last) const;
    struct TemplateLayerInsertion {
        int source;    // the index in the layer template, not a destination layer index
        QString name;  // its destination name, after avoiding full-name collisions
    };
    // The exact layer/name plan for an as-new insertion, without changing either scene.
    QVector<TemplateLayerInsertion> templateLayerInsertions(Scene const& piece) const;
    int insert(Scene const& piece, int frame);
    int pasteOnto(Scene const& piece, int frame, bool drawings = true, bool keys = true);
    static Scene pasteReady(Scene piece, bool drawings, bool keys, int room);

    QJsonObject toJson(QString const& folder = QString()) const;

    // ---- symbols ------------------------------------------------------------------------------
    // Layers kept together under a name: a character, a prop, a cycle.  A layer of the scene shows a symbol
    // (Layer::symbolId), and any number of layers may show the same one - change the symbol and they all change.
    struct Symbol {
        int id = 0;
        QString name;
        QVector<Layer> layers;      // index 0 is the back, as in a scene
        int frameCount = 1;
    };
    QVector<Symbol> symbols;
    static constexpr int kSymbolDepth = 6;      // symbols inside symbols, so deep and no deeper
    Symbol const* findSymbol(int id) const;
    // The layers of a symbol as a scene of their own: to paint, and to work on.
    Scene symbolScene(Symbol const& symbol) const;
    // All that a symbol shows on one of its frames, as one drawing.
    Drawing symbolPicture(int symbolId, int frame, int depth = 0) const;
    // Gives the layers that show a symbol (this one, or - 0 - any) their drawings anew.
    void refreshSymbolInstances(int symbolId = 0);
    void copyTiming(int from, int to);
    // After a change: the synced layers whose timing was not touched take that of the one whose timing was.
    void followSyncedTiming(Scene const& before);
    // A new drawing layer over `layer`, synced with it; and a layer synced with another (-1: with none any more).
    int addSyncedLayer(int layer);
    int insertControlPoint(int layer, int frame);
    // The frame on which the layer is nearest the control point (between the two keyframes it lies between).
    int controlPointFrame(int layer, int key, int control) const;
    QVector<int> controlPointFrames(int layer, int key) const;
    // The control point becomes a keyframe on that frame (locked in time); the frame, or -1.
    int lockControlPointInTime(int layer, int key, int control);
    // After a change: the clones of a layer whose drawings or timing it touched take them over.
    void followClones(Scene const& before);
    // A clone of the layer, over it; its place, or -1.  And a clone made a layer of its own again.
    int addCloneLayer(int layer, bool timing = true);
    void makeCloneIndependent(int layer);
    bool useDrawingsOf(int layer, int source);
    // The layer whose drawings it shows (another of its drawings-only group), or -1 for its own.
    int drawingsSource(int layer) const;
    void syncLayerWith(int layer, int other);
    int makeSymbol(QVector<int> const& layers, QString const& name);
    // Another layer that shows a symbol.  Returns where it is, or -1.
    int addSymbolInstance(int symbolId, int at = -1);
    // The layer showing a symbol becomes a peg (or, `inGroup`, a group) with copies of the symbol's layers under it.  Returns it, or -1.
    int expandSymbol(int layer, bool inGroup = false);
    void takeSymbol(int symbolId, Scene const& worked);
    // A symbol with one empty drawing layer in it.  Its id.
    int addEmptySymbol(QString const& name);
    // A symbol of its own for a layer that shows one: a copy, to change without changing the other.  Its id, or 0.
    int duplicateSymbol(int layer);
    // The Library's symbols: a copy of one (its id, or 0), another name for one, how many layers show one, and taking one away.
    int copySymbol(int id);
    bool renameSymbol(int id, QString const& name);
    int symbolReferences(int id) const;
    // The symbol and every layer that shows it (here and inside other symbols) taken away; how many such layers there were, or -1.
    int removeSymbol(int id);
    // Create Symbol from Drawing Selection: `piece` (art taken from drawing `drawing` of `layer`) made a symbol, shown by a new
    // layer above that one wherever it shows that drawing, moving as it moves.  The new layer, or -1.
    int makeSymbolFromArt(int layer, int drawing, Drawing const& piece, QString const& name);
    int cloneLayer(int layer);
    // The symbols these layers show - and those shown inside them, and so on.
    QVector<Symbol> symbolsUsed(QVector<Layer> const& by) const;
    static bool fromJson(QJsonObject const& json, Scene& out, QString* error, QString const& folder = QString());
    bool save(QString const& path, QString* error) const;
    // Saved as a folder: the scene file, a file for each drawing under elements/, the palettes under palette-library/ (and frames/ for renders).
    bool saveProject(QString const& path, QString* error) const;
    bool writeSceneFile(QString const& path, QJsonObject const& whole, QString* error) const;
    static bool load(QString const& path, Scene& out, QString* error);
    // The files of its folder the scene last loaded named but that could not be read.
    static QStringList& lastMissingFiles();
    // Whether the scene last loaded was saved as a folder (else it is an older scene kept all in one file).
    static bool& lastLoadUsedFolder();

private:
    friend class WiredGroupRig;
    static IkOptions s_ik;

    int m_frameCount = 24;
    int m_nextSwatchId = 1;
    int m_nextLayerId = 1;
};
