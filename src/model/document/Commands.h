// Eclipse - undoable edits.
//
// Every change to the scene goes through a Document, which pushes a command on its undo
// stack and emits `changed`.  Two kinds of command are enough for now: adding one stroke
// (cheap, the common case) and replacing the whole scene state (any structural edit).
#pragma once

#include "EclipseExport.h"

#include <QObject>
#include <QSet>
#include <QUndoStack>

#include <functional>

#include "model/scene/DrawingObjects.h"
#include "model/scene/Scene.h"

struct CellBlock {
    struct Row {
        bool holdsDrawings = false;
        QVector<Drawing> drawings;
        QVector<int> cells;        // one per frame of the block: index into `drawings`, or -1
        QVector<Keyframe> keys;    // their frames count from the start of the block
        QStringList labels;        // what each of `drawings` went by in its layer
        QString layerName;
        QPointF pivot;
    };
    // Paste Special: what becomes of the drawings (-1: copies, as a plain paste makes) ...
    enum DrawingMode { CopyDrawings = -1, TimingOnly, CreateMissing, CreateOverwrite, CreateRenamed };
    int drawingMode = CopyDrawings;
    // ... the parts of the keyframes pasted (Keyframe::Part), the layers met by name, the pivot taken along.
    int keyParts = 1023;
    bool matchNames = false;
    bool pastePivot = false;
    // The keyframes pasted added to what the layer pasted onto has there (Offset Keyframes).
    bool offsetKeys = false;
    // Only the drawings of the drawing layer the layer pasted onto shows where the paste begins (synced layers).
    bool currentSetOnly = false;
    // A drawing met by name and kept (timing only, create missing): it takes the pivot of the drawing copied.
    bool updateDrawingPivot = false;
    int frames = 0;
    QVector<Row> rows;
    bool isEmpty() const { return frames <= 0 || rows.isEmpty(); }
    // Preferences: copied for pasting, an animated layer's block has keyframes where it begins and ends (the motion pasted as it was).
    ECLIPSE_MODEL_API static bool forceEdgeKeys;
    // Pasted, the block leaves the keyframes where it lands as they are (Paste Special without keyframes).
    bool leaveKeys = false;
    // The same cells from the last frame to the first.
    CellBlock reversed() const;
    // The block `times` times over, one after the other.
    CellBlock repeated(int times) const;
    // ... as a cycle: plain, each time on from where the last ended (keyframes moved on: a walk), or there and back again.
    enum CycleKind { Repeat, RepeatOffset, PingPong };
    CellBlock cycled(int times, int kind) const;
};

class ECLIPSE_MODEL_API Document : public QObject {
    Q_OBJECT

public:
    explicit Document(QObject* parent = nullptr);

    Scene const& scene() const { return m_scene; }
    bool extendsPreviousExposure() const { return m_extendPrevious; }
    void setExtendPreviousExposure(bool on) { m_extendPrevious = on; }
    // A keyframe made new holds its pose up to the next one (stop-motion) instead of moving on to it.
    bool stopMotionKeys() const { return m_stopMotionKeys; }
    void setStopMotionKeys(bool on) { m_stopMotionKeys = on; }
    bool namesDrawingsByFrame() const { return m_nameByFrame; }
    void setNameDrawingsByFrame(bool on) { m_nameByFrame = on; }
    int undoLevels() const { return m_undoLevels; }
    void setSubstitutionCycles(bool on) { m_substitutionCycles = on; }
    bool substitutionCycles() const { return m_substitutionCycles; }
    void setUndoLevels(int levels);
    void setFovLimits(double minimum, double maximum);
    double minimumFov() const { return m_minimumFov; }
    double maximumFov() const { return m_maximumFov; }
    QUndoStack* undoStack() { return &m_undo; }

    // Replaces everything (new / open); clears the undo history.
    void reset(Scene const& scene);

    // ---- drawing ------------------------------------------------------------------------
    // Adds a stroke to the drawing shown at (layer, frame); creates a drawing there when
    // the cell is empty.
    void addStroke(int layer, int frame, Stroke const& stroke);
    int eraseAt(int layer, int frame, QPointF p, double radius);

    void setDrawing(int layer, int frame, Drawing const& drawing, QString const& text);
    void setPosedDrawing(int layer, int frame, Drawing const& drawing, QString const& text);

    struct ArtworkColourSelection {
        int layerId = 0;
        int frame = -1;
        quint64 drawingIdentity = 0;
        QVector<DrawingObjects::Ref> objects;
    };
    struct ArtworkColourUse {
        int swatch = Scene::kNoSwatch;
        int strokes = 0;
        int fills = 0;
    };
    struct ArtworkColourReview {
        QString issue;
        int layer = -1;
        int drawing = -1;
        int framesUsingDrawing = 0;
        int skipped = 0;
        QVector<ArtworkColourUse> sources;
        QVector<int> destinations;
    };
    ArtworkColourReview inspectArtworkColour(ArtworkColourSelection const& choice) const;
    bool replaceArtworkColour(ArtworkColourSelection const& choice, int source, int destination);

    // Exact authored binding targets; drawing is a zero-based bank position, not an exposure cell.
    struct PaletteRemapUse {
        int layerId = 0, drawing = -1, sheet = -1;
        quint64 drawingIdentity = 0;
        int strokes = 0, fills = 0;
        bool operator==(PaletteRemapUse const&) const = default;
    };
    struct PaletteRemapReview {
        QString issue;
        QVector<int> destinations;
        QVector<PaletteRemapUse> uses;
    };
    enum : int { minPaletteRemapRows = 2, maxPaletteRemapRows = 12, maxPaletteRemapMarks = 16384 };
    PaletteRemapReview inspectPaletteRemap(int source, QVector<PaletteRemapUse> const& targets) const;
    bool remapPaletteUses(int source, int replacement, QVector<PaletteRemapUse> const& reviewed);


    // A guarded reference review binds actual artwork slots and immutable image objects, not labels.
    struct StoryboardReferenceTarget {
        QString issue;
        QString layerName;
        int layerId = 0;
        QSize size;
        double fps = 0.0;
        QVector<quint64> identities;
        QVector<QImage> images;
    };
    StoryboardReferenceTarget inspectStoryboardReference(int layerId) const;
    // Null replacements leave that exact local frame unchanged. A returned issue means no edit.
    QString replaceStoryboardReferencePictures(StoryboardReferenceTarget const& reviewed, QVector<QImage> const& replacements);

    // ---- palette ------------------------------------------------------------------------
    int addSwatch(QString const& name, QColor const& color, int palette = 0);
    // Another palette of the scene, with one colour to start with.  Returns its place.
    int addPalette(QString const& name, int owner = 0);
    void renamePalette(int palette, QString const& name);
    void removePalette(int palette);
    void editSwatch(int id, QString const& name, QColor const& color);
    void setSwatchGradient(int id, Swatch::Kind kind, QVector<GradientStop> const& stops);
    // Makes a colour a texture colour: what has it shows this picture (a null picture: one colour again).
    void setSwatchTexture(int id, QImage const& texture);
    // Strokes and fills that used the swatch keep the colour it had.
    void removeSwatch(int id);
    // A colour moved up (-1) or down (+1) among those of its palette; and into another palette, at its end.
    bool moveSwatch(int id, int by);
    bool setSwatchPalette(int id, int palette);
    // Protected: the paint tools leave what has this colour as it is.
    bool setSwatchProtected(int id, bool on);
    // How depth is seen: in perspective, or (orthographic) with nothing bigger or smaller for it.
    bool setOrthographic(bool on);
    // The angle of view measured side to side (horizontal fit) or top to bottom.
    bool setFovAcross(bool on);
    bool setPaletteLink(int palette, QString const& path);
    bool updatePaletteFromFile(int palette);
    bool relinkFile(QString const& from, QString const& to);
    // Whose palette it is: the scene's (0) or a layer's (its id).
    bool setPaletteOwner(int palette, int owner);
    // A palette moved up (-1) or down (+1) in the list.
    bool movePalette(int palette, int by);
    // A palette of clones of another's colours, to override it with on some layers.  Its place.
    int clonePalette(int palette, QString const& name);
    // The colours of one palette brought into another: those it has by name already replace them in the drawings.
    bool mergePalette(int from, int into);
    // A new palette of the colours the given layers are drawn with; their drawings then use it.  Its place (-1: no colours).
    int paletteFromDrawings(QVector<int> const& layers, QString const& name, int owner = 0);
    // Colours and palettes taken out, as one step (palettes after colours; a palette keeps one colour at least).
    bool removeColours(QVector<int> const& swatches, QVector<int> const& palettes, QString const& text);
    // What is in colour `from` (on the given layers; all when empty) put in colour `to`.  How much changed.
    int recolour(int from, int to, QVector<int> const& layers = {});
    // What is in the colour loses its paint: areas go, lines are no longer seen (they still bound areas).
    int unpaintColour(int id, QVector<int> const& layers = {});
    // The colours mixed toward `tint`: by `amount` (0..1) of the way (blend), or by `amount` of the tint added (offset).
    bool tintColours(QVector<int> const& swatches, QColor const& tint, double amount, bool offset);
    // Colours added to a palette, as copies (or as clones) of these.  Their ids.
    QVector<int> addColours(QVector<Swatch> const& colours, int palette, bool clones);
    // The values (colour, gradient, texture) of these colours given to those, in order.
    bool setColourValues(QVector<int> const& targets, QVector<Swatch> const& values);
    bool setPaletteOverrides(int layer, QVector<int> const& palettes);
    int recoverColours();
    // Colours of another scene found here (by name and value) or made again in "Recovered Palette": their id -> id here.
    QHash<int, int> bringColours(QVector<Swatch> const& colours);

    // ---- exposure -----------------------------------------------------------------------
    // A new empty drawing starting at `frame` (the rest of the old exposure keeps its drawing).
    void newDrawing(int layer, int frame);
    bool renameDrawing(int layer, int frame, QString const& name);
    // The drawing shown on that frame is marked (Drawing::Mark) as a key, a breakdown or an in-between - or as nothing.
    bool markDrawing(int layer, int frame, int mark);
    // Frames of layers marked with a colour in the Timeline (an invalid colour: the marks go).
    bool markFrames(QVector<int> const& layers, int first, int last, QColor const& colour);
    // Every drawing of the layer is named after the frame it is first shown on.  False when that changes nothing.
    bool renameDrawingsByFrame(int layer);
    // ... or `prefix` and then its number in the layer ("arm-1", "arm-2" ...).
    bool renameDrawingsWithPrefix(int layer, QString const& prefix);
    bool exposeDrawing(int layer, int frame, QString const& label);
    // Holds the most recent earlier drawing through `frame`, filling any empty gap.
    void extendExposure(int layer, int frame);
    // Insert shifts later exposures; overwrite replaces them through the target frame.
    bool extendExposureTo(int layer, int from, int to, bool insert = false);
    void previewExposureCells(Scene const& before, int layer, QVector<int> const& cells);
    // Copies the drawing at `frame` into a new drawing starting there.
    void duplicateDrawing(int layer, int frame);
    void clearCell(int layer, int frame);
    // Takes the drawing shown at (layer, frame) out of the layer: every cell that showed it is empty.
    void deleteDrawing(int layer, int frame);
    // Shows another drawing of the layer on `frame` (to the end of its exposure).
    void substituteDrawing(int layer, int frame, int drawing);
    // Enforce Key Exposure: a substitution made in the middle of an exposure starts a new one there (off: the whole exposure is swapped).
    void setSubstitutionKeys(bool on) { m_substitutionKeys = on; }
    // Ripple Scene Markers: a marker moved takes the markers after it along.
    void setRippleMarkers(bool on) { m_rippleMarkers = on; }
    bool rippleMarkers() const { return m_rippleMarkers; }
    // A marker changed whole (its frames, name, colour and note); false when another starts on the same frame.
    bool setMarker(int index, Scene::Marker const& marker);
    void setSoloMode(bool on);
    bool substitutionKeys() const { return m_substitutionKeys; }
    // A drawing one place up or down the layer's list (its cells follow it).
    bool moveDrawing(int layer, int drawing, int direction);
    // Substitute Frame: the cell takes the drawing of the exposure after (or before) its own.
    void stepFrameSubstitution(int layer, int frame, int direction);
    // Insert Action Inbetween Drawing: an empty drawing, marked in-between, over the second half of the exposure at `frame`.
    int insertInbetweenDrawing(int layer, int frame);
    // The drawing after (+1) or before (-1) the one shown, going round at the ends.
    void stepSubstitution(int layer, int frame, int direction);
    // Substitute Drawing Next / Previous [Same Layer]: the next drawing (or the one before) of the same drawing layer.
    void stepSubstitutionInSet(int layer, int frame, int direction);
    bool stepDrawingSet(int layer, int frame, int direction);
    bool setDrawingSet(int layer, int frame, QString const& set);
    int applySkin(QVector<int> const& layers, QString const& set, int first, int last);
    int bakeDrivers(QVector<int> const& layers);
    // Reactions: the layers posed since `before` go back, and do on `frame` what they were posed to whenever the source's value is
    // what it is now.  (What is reacted to, and where it rests, as `lead` says.)  Returns why not, or nothing.  (CommandsReactions.cpp)
    QString recordReaction(Scene const& before, Reaction const& lead, int frame);
    void cancelReaction(Scene const& before);
    // How a reaction goes between its places, and how it follows through.
    void setReactionTiming(int layer, int reaction, int ease, int lag, double swing);
    // One stop of a reaction, or (below 0) all of it.
    void removeReaction(int layer, int reaction, int stop = -1);
    int moveLayerBeside(int layer, int target, bool behind);

    // ---- animation ----------------------------------------------------------------------
    // Sets (or adds) the keyframe of `layer` at `frame`, as one undo step named `text`.
    void setKeyframe(int layer, int frame, Pose const& pose, QString const& text);
    void setPartKeyframe(int layer, int frame, int part, Pose const& pose, QString const& text);
    // Animation tools edit the visible pose, routing linked values into editable function columns.
    bool animatePose(int layer, int frame, Pose const& from, Pose const& to, QString const& text,
                     int parts = Keyframe::AllParts, bool offset = false, int first = -1, int last = -1);
    // A keyframe at `frame` holding the pose the layer already has there.
    void insertKeyframe(int layer, int frame);
    void removeKeyframe(int layer, int frame);
    bool moveKeyframe(int layer, int from, int to);
    struct TransformKeyShift {
        struct Track {
            int index = -1;
            QString label;
            QVector<int> keys;
            int keyBefore = -1, keyAfter = -1;
        };
        QVector<Track> tracks;
        int first = 0, last = 0, sceneFrames = 0;
        QString issue;
    };
    // A shift previews and edits only ordinary transform keys on these exact layer ids.
    TransformKeyShift inspectTransformKeyShift(QVector<int> const& layerIds, int first, int last) const;
    static QString transformKeyShiftConflict(TransformKeyShift const& plan, int by);
    bool shiftTransformKeys(QVector<int> const& layerIds, int first, int last, int by);

    static constexpr int maxPegCycleRepeats = 8;
    struct PegPositionCycle {
        struct Key {
            int from = 0, to = 0;
            double x = 0.0, y = 0.0;
            bool operator==(Key const&) const = default;
        };
        int layerId = 0, layerIndex = -1;
        int first = 0, last = 0, end = 0, repeats = 0;
        QString layerName, issue;
        QVector<Key> source, generated;
        bool operator==(PegPositionCycle const&) const = default;
    };
    // Review and commit an exact bounded copy of only X/Y keys on one closed peg cycle.
    PegPositionCycle inspectPegPositionCycle(int layerId, int first, int last, int repeats) const;
    bool repeatPegPositionCycle(PegPositionCycle const& expected);

    static constexpr int maxExposurePatternFrames = 120;
    struct ExposurePattern {
        int layerId = 0, first = -1;
        QVector<quint64> cells;     // Drawing edit identities, or zero for a blank cell.
        QString issue;
        bool operator==(ExposurePattern const&) const = default;
    };
    ExposurePattern captureExposurePattern(int layerId, int first, int last) const;
    QString exposurePatternStampIssue(ExposurePattern const& pattern, int layerId, int first, int last) const;
    bool stampExposurePattern(ExposurePattern const& pattern, int layerId, int first, int last);
    bool isExposurePatternHistoryStep(bool redo) const;

    static constexpr int maxSynchronizedExposureLayers = 6;
    struct SynchronizedExposurePattern {
        QVector<ExposurePattern> rows;
        QVector<QVector<quint64>> banks; // Complete, ordered drawing identities on each exact row.
        QString issue;
        bool operator==(SynchronizedExposurePattern const&) const = default;
    };
    SynchronizedExposurePattern captureSynchronizedExposurePattern(QVector<int> const& layers, int first, int last) const;
    QString synchronizedExposureStampIssue(SynchronizedExposurePattern const& pattern, QVector<int> const& layers,
                                           int first, int last) const;
    bool stampSynchronizedExposurePattern(SynchronizedExposurePattern const& pattern, QVector<int> const& layers,
                                          int first, int last);
    bool isSynchronizedExposureHistoryStep(bool redo) const;

    struct RigPoseChannels {
        int id = 0;
        double x = 0.0, y = 0.0, rotation = 0.0;
    };
    struct RigPoseCapture {
        QString issue;
        QByteArray layout;
        QVector<RigPoseChannels> values;
        int frame = -1;
    };
    struct RigPoseReview {
        struct Peg {
            QString label;
            int layer = -1;
            RigPoseChannels current, proposed;
            int changes = 0, conflicts = 0;
        };
        QString issue;
        QVector<Peg> pegs;
        int changes = 0;
    };
    QByteArray rigPoseLayout() const;
    RigPoseCapture captureRigPose(QVector<int> const& pegIds, int frame) const;
    RigPoseReview reviewRigPose(RigPoseCapture const& pose, QVector<int> const& pegIds, int frame) const;
    bool applyRigPose(RigPoseCapture const& pose, QVector<int> const& pegIds, int frame);

    // ---- morphing ---------------------------------------------------------------------------
    // From the key drawing `frame` shows to the next key drawing of the layer: the frames in
    // between show drawings made on the way from the one to the other.  False when there is
    // no next key drawing, no frame in between, or a morphing there already.
    bool createMorph(int layer, int frame);
    // The morphing `frame` lies in taken away (the frames show the first drawing again).
    bool deleteMorph(int layer, int frame);
    bool setMorphEase(int layer, int frame, double easeIn, double easeOut);
    // The velocity curve of the morphing on that frame (see Morph::velocity); none: the eases say.
    bool setMorphVelocity(int layer, int frame, QVector<QPointF> const& points);
    // The hints of a morphing of the layer (by its number among them): what is to go to what.
    bool setMorphHints(int layer, int index, QVector<QLineF> const& hints, QString const& text);
    // The morphing layers of a morphing of the layer (Morph::groups), in place of what it had.
    bool setMorphGroups(int layer, int index, QVector<Morph::Group> const& groups, QString const& text);
    // The drawings in between made real drawings of the layer, one a frame; the morphing goes.
    bool convertMorph(int layer, int frame);
    // A morphing of the layer (by its number) with other options - hint types, quality, flatten, morphing layer timing and
    // deformation paths - its first frame kept.
    bool setMorph(int layer, int index, Morph const& morph, QString const& text);
    // Suggest Hints: hints the program finds between its two key drawings, added to its own; how many.
    int suggestMorphHints(int layer, int index);
    // Insert Morphing Key Drawing: the drawing in between on `frame` made a key drawing of its own, the morphing split in two
    // there (one with no morphing layers only; `why` says why not).
    bool insertMorphKey(int layer, int frame, QString* why = nullptr);
    // Replace Morphing Length: the first key drawing of the morphing `frame` lies in exposed so many frames (what comes after
    // moved along).
    bool setMorphLength(int layer, int frame, int length);
    // The first (0), previous (1), next (2) or last (3) frame of the morphing `frame` is in, or -1.
    int morphFrame(int layer, int frame, int which) const;
    // Export / Import Transformations: the keyframes of layers as a file of their own; read back onto layers (as many as
    // the file has, in order, else by name) from `frame` on, as one step.  How many layers took them.
    QByteArray exportTransformations(QVector<int> const& layers) const;
    int importTransformations(QByteArray const& file, QVector<int> const& layers, int frame, QString* error = nullptr);
    void setKeyTween(int layer, int frame, bool tween);
    void clearKeyframes(int layer);
    void setKeyEase(int layer, int frame, double easeIn, double easeOut, double liftIn = 0.0, double liftOut = 0.0);
    // The Function view.  Values' own curves at keyframes, set or dropped (`drop`), as one step.
    struct CurveChange {
        int frame = 0;
        ValueCurve curve;
        bool drop = false;
    };
    void setValueCurves(int layer, QVector<CurveChange> const& changes, QString const& text);
    // Values (Driver::Value) set on frames: on the keyframes there, or on new ones that set just those values.
    struct ValueChange {
        int frame = 0;
        int value = 0;
        double to = 0.0;
    };
    void setKeyValues(int layer, QVector<ValueChange> const& changes, QString const& text);
    // Some values' points (frame, Keyframe::Part bits) moved by `by` frames, the rest of their keyframes staying (see devnotes).
    bool moveValuePoints(int layer, QVector<QPair<int, int>> const& points, int by, QString const& text);
    // Values taken out of keyframes (frame, Keyframe::Part bits): a keyframe left setting nothing goes.
    void removeKeyValues(int layer, QVector<QPair<int, int>> const& points, QString const& text);
    // Values' curves from one keyframe to the next shaped as an ease (Layer::shapeSegment), as one step.
    struct SegmentEase {
        int layer = 0;
        int value = 0;
        int from = 0, to = 0;       // the frames of the two keyframes
        QPointF leave, arrive;
    };
    void setSegmentEases(QVector<SegmentEase> const& eases, QString const& text);
    // Function columns.  A new one (its name made unique): its id.  Changed as a whole (found by its id); taken away (the
    // values linked to it go back to their keyframes); renamed.
    int addFunction(FunctionColumn column, QString const& text);
    void setFunction(FunctionColumn const& column, QString const& text);
    void removeFunction(int id);
    bool renameFunction(int id, QString const& name);
    // A value of a layer linked to a column (0: back to its own keyframes).
    void linkValue(int layer, int value, int function, QString const& text);
    // A layer value's animation made into a new column of that kind, linked to it: the column's id (0: none made).
    int storeAsFunction(int layer, int value, int kind);
    // A column made another kind, its values kept (sampled on each frame when they must be); in a new column when `intoNew`.
    int convertFunction(int id, int kind, bool intoNew);
    // Create Separate beziers: the 3D path a layer's position is linked to made into a Bezier column for each of X, Y and Z (linked instead); how many were made.
    int separatePath(int layer);
    // Share Functions: the animated values of the first layer kept in function columns (made when they are not), and the same values of the others linked to them; how many values.
    int shareFunctions(QVector<int> const& layers);
    // A column converted, as convertFunction; `relink` moves the values linked to the old column to the new one (Create a new column and update links).
    int convertFunctionRelinked(int id, int kind);
    // A 3D path's or velocity-based column's velocity points made eased, or Bezier again; into a new column (linked instead with `relink`) when asked.
    int convertVelocity(int id, bool intoNew, bool relink);
    void setEffects(int layer, QVector<Effect> const& effects, QString const& text);
    // Takes effect `index` out, and its amounts out of the keyframes.
    void removeEffect(int layer, int index);
    // The amount of an animated effect on `frame`: sets a keyframe there.
    void setEffectAmount(int layer, int frame, int index, double amount);
    // Where the node of the layer stands in the Node View.
    void setNodePos(int layer, QPointF pos);
    // Which bone of its parent the layer rides on (-1: none).
    void setParentBone(int layer, int bone);
    // Copy Current Position to Resting Position: the bones and curve deformer as posed on `frame` made their rest (every
    // keyframe keeping its pose); and back: the rest keyed on `frame`.  False when there is nothing posed / no deformer.
    bool copyPoseToRest(int layer, int frame);
    bool copyRestToPose(int layer, int frame);
    // Enable Deformation (Deformation Switch): how much of the layer's deformation shows from `frame` (0 none, 1 all), keyed.
    bool setDeformEnabled(int layer, int frame, double amount);
    // Kinematic Output: a peg that follows bone `bone` of the layer's chain (what is put under it goes where the bone goes).
    int addKinematicOutput(int layer, int bone);
    // Point Kinematic Output: a peg that follows points (trackers) of the layer's deformed drawing; and its trackers changed.
    int addPointKinematicOutput(int layer, QVector<QPointF> const& trackers, int sampling);
    // Set Transformation: the drawing exposed on `frame` gets a deformation of its own (a copy of the layer's chain at rest,
    // to be changed with the Rigging tool); off (Default Transformation): it goes back to the layer's.  Its index, or -1 (`error`).
    int setDrawingTransformation(int layer, int frame, bool own, QString* error = nullptr);
    // Convert to New Drawing and Add Deformation Chain: the drawing as bent on `frame` made a new drawing, exposed from there,
    // whose own chain at rest is the chain as posed there.  Its index, or -1 (`error`).
    int convertToNewDrawingWithChain(int layer, int frame, QString* error = nullptr);
    // The layer's point deformer replaced (`removed`: the point taken out, whose moves the keyframes lose too).
    void setPointDeformer(int layer, PointDeformer const& deformer, QString const& text, int removed = -1);
    // The Deform tool's Apply: the drawing exposed on `frame` made as the layer's deformers bend it there (its deformers then at
    // rest on that frame).  False when nothing is bent there.
    bool applyDeformation(int layer, int frame);
    // The curve deformer as a whole on `frame` (Edit Deform Path): turned about the middle of its points, and moved (keyed).
    bool transformWarpPose(int layer, int frame, double degrees, QPointF by);
    // Paste on Next Drawings: the deformation in `pose` (its bones' turns, curve and point moves) made part of each of the next
    // `count` drawings exposed after `frame`, growing in from the first to the last as the eases say (0..1 each).  How many.
    int pasteDeformationOnNext(int layer, int frame, Pose const& pose, int count, double easeIn, double easeOut);
    void setTrackers(int layer, QVector<QPointF> const& trackers, int sampling);
    void setActiveCamera(int layer);
    // The Camera view shows that layer and what hangs under it (-1: the whole scene).
    void setDisplay(int layer);
    // The scene's write outputs, all at once.
    void setWrites(QVector<Scene::Write> const& writes);
    void setFov(int layer, double degrees, int frame = 0);
    // The chain at rest changed; with `frame`, that of the drawing exposed there when it has one of its own.
    void setBones(int layer, QVector<QPointF> const& joints, QString const& text, int frame = -1);
    // The curve or envelope deformer of a drawing layer (see Layer::warp); no points takes it away.
    void setWarp(int layer, QVector<QPointF> const& points, bool closed, QString const& text);
    // Moves the pivot without moving the artwork at any keyframe.
    void setPivot(int layer, QPointF pivot);

    // ---- structure ----------------------------------------------------------------------
    int addLayer(int above);
    // A layer for each drawing, above `source` and attached to it, shown for `length` frames from `start`; one step to undo.
    void addDrawingLayers(int source, int start, int length, QVector<Drawing> const& drawings, QString const& text);
    // The node graph replaced by another (one step to undo).
    void setGraph(NodeGraph const& graph, QString const& text);
    int createSymbol(QVector<int> const& layers, QString const& name);
    int insertSymbol(int symbolId, int above);
    // Pasted from the Library (Paste Special > Symbols): the symbol itself shown (Reuse Existing Elements) or a copy of its own
    // (its elements duplicated); every frame of it exposed from frame 0 (Paste all Frames of the symbol) or only its first frame,
    // on `frame`. The new layer, or -1.
    int insertSymbol(int symbolId, int above, bool reuse, bool allFrames, int frame);
    int expandSymbol(int layer, bool inGroup = false);
    // A new symbol with one empty drawing layer, and a layer above `above` that shows it.  Returns that layer.
    int insertEmptySymbol(QString const& name, int above);
    // The layer gets a symbol of its own: a copy of the one it shows.
    bool duplicateSymbol(int layer);
    // The Library's symbols: a new empty one (no layer shows it yet), a copy, another name, and taking one away with every
    // layer that shows it (only outside symbols; -1 otherwise).  Ids, or 0 / false / -1.
    int addLibrarySymbol(QString const& name);
    int copySymbol(int id);
    bool renameSymbol(int id, QString const& name);
    int deleteSymbol(int id);
    int createSymbolFromArt(int layer, int drawing, Drawing const& piece, QString const& name);
    // Clone: a second layer that shows the same drawings (see Scene::cloneLayer).  Returns it, or -1.
    int cloneLayer(int layer);
    bool enterSymbol(int symbolId);
    bool leaveSymbol();
    bool insideSymbol() const { return !m_around.isEmpty(); }
    // The symbol being worked on (0 outside symbols).
    int currentSymbolId() const { return m_around.isEmpty() ? 0 : m_around.last().symbolId; }
    // The symbols gone into, the outermost first, by name.
    QStringList symbolTrail() const;
    // The scene as it is to be saved: the outermost one, with what is being worked on inside symbols put back.
    Scene wholeScene() const;
    bool unsaved() const;
    void setSaved();
    // The scene counted as changed since it was saved (a scene put back that had unsaved changes).
    void markUnsaved() { m_unsavedInside = true; }
    int addPeg(int above);
    // The camera of the scene, in front of everything; made if there is none yet.
    int addCamera();
    // A colour-card behind everything.
    int addColourCard();
    // An empty group just above `above`.
    int addGroup(int above);
    // A group in the place of `layer`, with `layer` in it.  Returns the index of the group.
    int groupLayer(int layer);
    // The same with several layers: the group goes over the front one of them.
    int groupLayers(QVector<int> const& layers);
    int importDrawings(int layer, QString const& name, int frame, QVector<Drawing> const& drawings, int hold = 1);
    int importDrawingSequence(int layer, QString const& name, int frame, QVector<Drawing> const& drawings, QVector<int> const& holds);
    // New layers put on top, as one step: each attached to the one `parents` gives (an index into `layers`, -1 for none), its first drawing shown from `frame` for `hold` frames; the index of the last.
    int importLayers(QVector<Layer> const& layers, QVector<int> const& parents, int frame, int hold, QString const& undoText);
    int insertTemplate(Scene const& piece, int frame);
    // The piece put onto the layers of the same names (Scene::pasteOnto); -1 when they are not all there.
    int pasteTemplateOnto(Scene const& piece, int frame, bool drawings = true, bool keys = true);
    int mergeLayers(QVector<int> const& layers);
    // Merge Selected Drawings: on each frame from `first` to `last`, the drawings of the layers merged into the front one's (in its own coordinates),
    // the others' cells there left empty; how many frames; `moved` says whether any came from a layer standing elsewhere (repositioned).
    int mergeDrawings(QVector<int> const& layers, int first, int last, bool* moved = nullptr);
    int addBone(int current);
    // A quadmap just above `above`, its corners those of the frame.
    int addQuadmap(int above);
    // An annotation column: notes and pen marks down the Xsheet; nothing in the picture.
    int addAnnotation(int above);
    void setCardColor(int layer, QColor const& color);
    void setBoneLength(int layer, double length);
    int addSyncedLayer(int layer);
    // Pose controllers (see Scene::Controller).  `controller` is its place in the scene's list.
    int addController(QString const& name, QVector<int> const& layers);
    void removeController(int controller);
    // A Master Controller: a controller whose controls its script makes (Scene::Controller::master). Its place, or -1.
    int addMasterController(QString const& name, QVector<int> const& layers, QString const& script);
    void setControllerScript(int controller, QString const& script);
    // Master Controller - Set data: what its script keeps between runs.
    void setControllerData(int controller, QString const& data);
    // Convert to Split Position: the layers' positions made separate (x, y and z each its own way), with their path kept - each
    // span that bent along control points keyed on every frame (or only at the keyframes, when `keysOnly`). Remove Split
    // Position: back to a path through the keyframes. The layers changed.
    int convertToSplitPosition(QVector<int> const& layers, bool keysOnly);
    int convertToPathPosition(QVector<int> const& layers);
    void renameController(int controller, QString const& name);
    // The poses (and drawings) the controller's layers have on `frame`, kept as a state; or put in place of one.
    int addControllerState(int controller, int frame, QString const& name);
    // Controller options (blend, interpolation, grid, timeline, default, how it shows in the Camera view) - its states, layers
    // and keyframes kept; positions duplicated, renamed, trained; positions made from keyframes; baking; cleaning; reset.
    void setControllerOptions(int controller, Scene::Controller const& options, QString const& text);
    int duplicateControllerState(int controller, int state);
    bool renameControllerState(int controller, int state, QString const& name);
    int trainNearestState(int controller, int frame);
    int autoCreatePositions(int controller);
    int bakeController(int controller, int from, int to);
    int bakeAllControllers();
    // Create Controller Timing (Set Controller Drawing Timing): the drawings its layers show set on every frame from `from` to `to`,
    // as the controller's keys put them (the nearest state's). The frames set.
    int createControllerTiming(int controller, int from, int to);
    // Create Controller Drawings: each state given a drawing of its own on each of its drawing layers (a copy of the one it shows,
    // named after the state), to be redrawn for that state. The drawings made.
    int createControllerDrawings(int controller);
    int cleanControllers();
    void resetController(int controller, int frame);
    void applyTimelineController(int controller, int frame, double value);
    void replaceControllerState(int controller, int state, int frame);
    void removeControllerState(int controller, int state);
    void applyController(int controller, int frame, double value);
    void setControllerPoint(int controller, bool on);
    // Where a state lies on the pad of a 2D point controller (0..1 across and down).
    void moveControllerState(int controller, int state, QPointF at);
    void applyControllerPoint(int controller, int frame, QPointF where);
    // Control points of a layer's motion path (see Scene).  `key` is the keyframe the stretch starts at.
    int insertControlPoint(int layer, int frame);
    void moveControlPoint(int layer, int key, int control, QPointF to);
    void moveControlPointInSpace(int layer, int key, int control, QPointF to, double depth);
    bool offsetPath(int layer, QPointF by);
    // Static Camera Transform: every keyframe of the camera (and its path) moved by the same amount; one without keyframes gets one that holds.
    bool offsetCamera(int camera, QPointF by, double depth);
    // A value of the layer (Driver::Value) moved by `by` in every keyframe alike; false when a column or another layer gives it.
    bool offsetValue(int layer, int value, double by);
    void removeControlPoint(int layer, int key, int control);
    // How far a control point stands towards the camera: the path bends in depth through it.
    void setControlPointDepth(int layer, int key, int control, double z);
    int lockControlPointInTime(int layer, int key, int control);
    void setPathShape(int layer, int key, double tension, double continuity, double bias);
    // A clone of the layer: the same drawings and timing, changed on either; its place, or -1.
    int addCloneLayer(int layer, bool timing = true);
    void makeCloneIndependent(int layer);
    // IK Clear All Affected Keyframes: the keyframes on `frame` of the layers the IK tool turns when `layer` is pulled. How many.
    int clearIkKeyframes(int layer, int frame);
    // Advanced Element Mode (Layer Properties): the layer shows the drawings of another (-1: its own again).
    bool useDrawingsOf(int layer, int source);
    void syncLayerWith(int layer, int other);
    // IK constraints of a bone: left out of IK; and whether it is turned only between two angles, and which.
    void setIkConstraints(int layer, bool excluded, bool limited, double minimum, double maximum);
    // Rigging > IK Constraints: on the layers given - "nail", "orientation", "x", "y" set (one step); "min" / "max": the angle
    // each has on `frame` becomes its least / greatest (limits on); "none": all their IK constraints taken off.
    bool setIkConstraint(QVector<int> const& layers, QString const& which, int frame);
    // Apply IK Constraints: the held parts kept, from frame `from` to `to`, where they are on `from` (one step).
    int applyIkConstraints(int from, int to);
    // A layer's constraint and Transform Loop set (one step); its Active Value keyed on `frame`.
    void setConstraint(int layer, Constraint const& constraint, QString const& text);
    void setLoop(int layer, int type, int start, int end);
    void setConstraintValue(int layer, int frame, double value);
    void setQuad(int layer, QVector<QPointF> const& corners, int frame = 0);
    void insertWarpPoint(int layer, QVector<QPointF> const& points, int index, double along);
    bool convertDeformed(int layer);
    void shiftPoses(int layer, int frame, Pose const& from, Pose const& to, QString const& text, int first = -1, int last = -1);
    // A sound layer in front, named after the file, starting on `startFrame`.
    int addSound(QString const& file, int startFrame);
    void setSoundStart(int layer, int frame);
    // A sound layer's clips (the first one's file becomes the layer's file), its gain and its effects.
    void setSoundClips(int layer, QVector<SoundClip> const& clips, QString const& text);
    void setSoundVolume(int layer, double volume);
    void setSoundEffects(int layer, QVector<SoundEffect> const& effects, QString const& text);
    // Import Sound Clip: a file added to a sound layer, starting on a frame of the scene; the clip's place, or -1.
    int addSoundClip(int layer, QString const& file, int frame);
    // Split Sound Clip: the clip playing on that frame of the scene made two there. False when none is, or it loops.
    bool splitSoundClip(int layer, int frame, QString* why = nullptr,int selected=-1);
    // Insert Silent Cells in Sound: `count` frames of silence put in at that frame, what plays after it moved later.
    bool insertSilentCells(int layer, int frame, int count, QString* why = nullptr);
    void setLipSync(int layer, QString const& shapes, QString const& text);
    void setMouth(int layer, int frame, QChar shape);
    bool mapLipSync(int soundLayer, int target, QVector<int> const& drawingFor);
    int addParentPeg(int layer);
    // -1 detaches.  False when it would make a loop.
    bool setParent(int layer, int parent);
    void removeLayer(int layer);
    void moveLayer(int layer, int delta);
    void renameLayer(int layer, QString const& name);
    void setLayerVisible(int layer, bool visible);
    void setLayerLocked(int layer, bool locked);
    // An art layer (Drawing::Sheet) of the layer's drawings shown in the picture, or left out of it.
    void setLayerSheetShown(int layer, int sheet, bool shown);
    // A drawing layer painted in pixels (a bitmap layer), or drawn in lines.
    void setLayerBitmap(int layer, bool bitmap);
    void setLayerSolo(int layer, bool solo);
    void setLayerCollapsed(int layer, bool collapsed);
    // An invalid colour gives the row its usual grey back.
    void setLayerColor(int layer, QColor const& color);
    void setAllLocked(bool locked, int except = -1);
    void setAllVisible(bool visible, int except = -1);
    void disableOtherLayers(int current);
    void setAllCollapsed(bool collapsed);
    void clearSolo();
    // A copy of the layer in front of it.  Returns its index.
    int duplicateLayer(int layer);

    // ---- blocks of cells ----------------------------------------------------------------
    // What is in the frames `first`..`last` of these layers.
    CellBlock copyCells(QVector<int> const& layers, int first, int last, bool edgeKeys = false) const;
    // Empties those cells: no drawing shown, no keyframe.
    void clearCells(QVector<int> const& layers, int first, int last, QString const& text);
    void pasteCells(QVector<int> const& layers, int frame, CellBlock const& block);
    // A copied source is read only; moving also clears its cells.
    bool cellDropEditsLockedLayer(QVector<int> const& from, QVector<int> const& to, bool copy) const;
    // insert: the cells already there are pushed on to make room, not overwritten.
    void moveCells(QVector<int> const& from, int first, int last, QVector<int> const& to, int frame, bool copy, bool insert = false);
    // One change made to several layers, as one undo step.
    void editLayers(QVector<int> const& layers, QString const& text, std::function<void(Layer&)> const& change);
    // Any change to the scene as a whole, as one step to undo.
    void editScene(QString const& text, std::function<void(Scene&)> const& change);
    void removeLayers(QVector<int> const& layers);

    // ---- exposure, moving what follows --------------------------------------------------
    // One more cell of the drawing at `frame`; the cells after move along (the last one
    // of the layer falls off the end of the scene).
    void increaseExposure(int layer, int frame);
    void addKeyExposure(int layer, int frame);
    void removeKeyExposure(int layer, int frame);
    void removeDuplicateKeyExposures(int layer, int first, int last);
    // Takes the cell at `frame` out; the cells after move back.
    void decreaseExposure(int layer, int frame);
    // Makes the exposure `frame` is in exactly `length` cells long.
    void setExposure(int layer, int frame, int length);
    // An empty cell at `frame`, pushing the rest along.
    void insertBlankCell(int layer, int frame);
    // Takes the whole exposure `frame` is in out and pulls the rest back.
    void clearExposureAndPull(int layer, int frame, int count = 0);
    // Every empty cell after a drawing holds that drawing.
    void fillEmptyCells(int layer);
    void setCells(int layer, int first, QVector<int> const& drawings, QString const& text);
    void setFrameCount(int count);
    void setGuides(QVector<Scene::Guide> const& guides, QString const& text);
    // The names and values kept with a layer, or - for -1 - with the scene.
    void setMetadata(int layer, QVector<QPair<QString, QString>> const& pairs, QString const& text);
    // The pictures of the Reference view.
    void setReferences(QStringList const& files, QString const& text);
    // Shift and Trace: where a drawing is shown to trace from (identity: where it is); and the Desk.
    bool setTrace(int layer, int drawing, QTransform const& trace, QString const& text);
    bool clearTraces(int layer);
    void setDesk(QVector<Scene::DeskItem> const& desk, QString const& text);
    int addMarker(int frame, int length, QString const& name, QColor const& color);
    void editMarker(int index, QString const& name, QColor const& color);
    bool setMarkerNote(int index, QString const& note);
    void removeMarker(int index);
    bool moveMarker(int index, int frame);
    void setLayerOnion(int layer, bool onion);
    void insertFrames(int at, int count);
    // Takes the frames `first`..`last` out of the scene, which keeps one frame at least.
    void removeFrames(int first, int last);
    // The same exposure command on several layers, as one undo step.
    void beginMacro(QString const& text);
    void endMacro();
    // While set, each edit joins the undo step before it when that one was made under the same key (a wheel or a drag on one box).
    void setEditKey(QString const& key) { m_editKey = key; }
    QString editKey() const { return m_editKey; }
    // `fov` (above 0): the angle of view of the camera size; a camera that had the old one, and does not key it, takes it.
    void setSceneSettings(int width, int height, double fps, double fov = 0.0);
    // Scene Settings > Colour: colour space management on or off, the working colour space, how texture swatches and palette colours are read.
    void setColourManagement(bool on, QString const& working, QString const& textures, bool palettesInSrgb);
    // Scene Settings: the Texture Pixel Density a layer made bitmap starts with.
    void setDefaultBitmapResolution(int percent);

signals:
    void changed();
    void resetDone();
    // The scene worked on is another one: a symbol gone into or come out of (by undo and redo too).
    void levelChanged();

private:
    friend class SceneStateCommand;
    friend class AddStrokeCommand;
    friend class StoryboardReferencePicturesCommand;
    friend class RepeatPegCycleCommand;
    friend class ExposurePatternCommand;

    ExposurePattern captureExposureRow(int layerId, int first, int last, bool allowBlank) const;
    QString planExposurePatternStamp(ExposurePattern const& pattern, int layerId, int first, int last,
                                     QVector<int>* replacement, bool allowBlank = false) const;
    QString planSynchronizedExposureStamp(SynchronizedExposurePattern const& pattern, QVector<int> const& layers,
                                          int first, int last, QVector<QVector<int>>* replacement) const;
    friend class SymbolLevelCommand;

    // Runs `edit` on a copy of the scene and pushes the result as one undo step.
    template <class Edit> void apply(QString const& text, Edit edit);
    // Camera angles an edit changed (keyed, or through a column only camera angles follow) kept within the preference limits.
    void limitFov(Scene& after) const;
    void setScene(Scene const& scene);
    void setAllVisibleExcept(bool visible, QSet<int> const& keep);
    void replaceDrawing(int layer, int frame, Drawing const& drawing, QString const& text, bool posed);

    Scene m_scene;
public:
    // (For the step of undo that goes into a symbol or out of one.)
    struct Around {
        Scene scene;        // the scene the symbol was gone into from
        int symbolId = 0;
    };

private:
    QVector<Around> m_around;
    bool m_unsavedInside = false;       // (what was not saved when the list of things to undo was emptied)
    bool m_extendPrevious = false;
    bool m_stopMotionKeys = false;
    // A keyframe of that pose on that frame; one made new is stop-motion if that is asked for.
    void keyOn(Layer& layer, int frame, Pose const& pose) const;
    bool m_nameByFrame = false;
    int m_undoLevels = 0;
    double m_minimumFov = Layer::kMinFov, m_maximumFov = Layer::kMaxFov;
    bool m_substitutionCycles = true;
    bool m_substitutionKeys = true;
    bool m_rippleMarkers = false;
    QUndoStack m_undo;
    struct EditGroup {
        QString text;
        bool opened = false;
    };
    QVector<EditGroup> m_editGroups;
    QString m_editKey;
    QString paletteRemapHistoryBlock() const;
    void pushUndo(QUndoCommand* command);
};
