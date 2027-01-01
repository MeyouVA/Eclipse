// Eclipse - the main window.  Its menus, toolbars and shortcuts come from the resource
// files through the action manager; the window is the "window" responder, and the slots
// below are what those files call.
#pragma once

#include "EclipseExport.h"

#include <QJsonObject>
#include <QPointer>
#include <QElapsedTimer>
#include <array>
#include <functional>
#include <memory>
#include <QMainWindow>
#include <QUrl>
#include <QTimer>

#include "audio/sound/SoundPlayer.h"
#include "model/geometry/Model3D.h"

class SoundEditor;
class QDialog;
class MorphInspector;
struct Drawing;
struct ScanSettings;
class ActionManager;
class Canvas;
class Document;
class LayerPanel;
class NodeView;
class QComboBox;
class QDockWidget;
class QHBoxLayout;
class QListWidget;
class Xsheet;
class QLabel;
class QMenu;
class QPrinter;
class QProgressDialog;
class QSlider;
class QSpinBox;
class QCheckBox;
class QTimer;
class QToolBar;
class SubstitutionPanel;
class PalettePanel;
class ColourEditor;
#include "animation/ui/timeline/Timeline.h"
class ViewTitleBar;
class QToolButton;
class WorkspaceShelf;
struct WindowRigPoseShelf;
struct WindowFrameComparison;
struct WindowDrawingTakes;

struct MovieChoices {
    int first = 0;
    int last = -1;
    int percent = 100;
    int quality = 18;
    int codec = -1;         // as MovieExport::Options
    int speed = 1;
    int audioKbps = 192;
    bool transparentBackground = false;
    bool timecode = false;  // the time code written on each frame
    bool frameNumber = false;   // the frame's number written on it
    QColor background;      // the background colour (invalid: the scene's)
    int width = 0, height = 0;  // a size of one's own (0: by `percent`)
    QString colourSpace;    // empty: the working space
};

class ECLIPSE_UI_API MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    // (Lets go of the application's signals first: nothing reaches a window half taken apart.)
    ~MainWindow() override;

    bool openFile(QString const& path);
    QJsonObject projectUiState() const;
    void restoreProjectUi(QJsonObject const& state);
    // The frames playback runs between (the first is 0).  `stop` -1 is the end of the scene.
    void setPlayRange(int start, int stop);
    int playStart() const { return m_playStart; }
    // How fast playing goes, as a percentage of the scene's own rate (sound only at 100).
    int playbackSpeed() const { return m_playSpeed; }
    void setPlaybackSpeed(int percent);
    int playStop() const;
    bool createScene(QString const& path, int width, int height, double fps, double fov = 0.0);
    ActionManager* actions() const { return m_actions; }

    // ---- workspaces: named arrangements of the views ------------------------------------
    // The ones that come with the program, then the ones the user saved.
    QStringList workspaces() const;
    QString currentWorkspace() const { return m_workspace; }
    // Remembers the arrangement of the current workspace and shows that of `name`.
    void switchWorkspace(QString const& name);
    bool renameWorkspace(QString const& name, QString const& to);
    QString duplicateWorkspace(QString const& name);
    bool deleteWorkspace(QString const& name);
    bool moveWorkspace(QString const& name, int by);
    // Whether a workspace is in the toolbar's list (all of them are, to begin with).
    bool workspaceInToolbar(QString const& name) const;
    void setWorkspaceInToolbar(QString const& name, bool shown);
    // Preferences: the arrangement kept as it is left (on), or only when saved (off: asked on quitting if it changed).
    bool autoSavesWorkspace() const { return m_autoSaveWorkspace; }
    // Preferences: an undo (or redo) of a change to another drawing goes to that drawing.
    bool restoresDrawingOnUndo() const { return m_restoreDrawingOnUndo; }
    // Scene > Remove Unused Files: the files of the scene's media folder that the scene no longer uses (to the Recycle Bin).
    Q_INVOKABLE void onActionRemoveUnusedFiles();
    QStringList unusedFiles() const;
    // File > Manage Versions: the scene's versions (name, name_v2, name_v3 ...) - opened, or deleted.
    Q_INVOKABLE void onActionManageVersions();
    QStringList sceneVersions() const;
    // Scene Markers: a marker of one frame on the current frame.
    Q_INVOKABLE void onActionMarkCurrentFrame();
    // File > Delete Backup Files: the scene's backup copies (name.ecl~, name_backup_*) to the Recycle Bin.
    Q_INVOKABLE void onActionDeleteBackupFiles();
    QStringList backupFiles() const;
    // Preferences: a red border round the view in use.
    void setCurrentViewBorder(bool on);
    bool currentViewBorder() const;
    void setCurrentViewBorderColour(QColor const& colour);
    QColor currentViewBorderColour() const;
    // Preference sets: every preference saved to a file (an ini file), loaded back, or all put back as they were at first.
    bool savePreferenceSet(QString const& path) const;
    bool loadPreferenceSet(QString const& path);
    static QStringList languages();
    static bool installLanguage(QString const& code);
    void restoreDefaultPreferences();
    // The Style Editor: the user's additions to the look.
    void showStyleEditor();
    // Whether the arrangement is not as the workspace was when it was opened or last saved.
    bool workspaceChanged() const;
    void holdBackFloating();
    void restoreWorkspace();
    // ---- help, updates, what the program says about itself ----
    // What the program does when it starts (from main): usage statistics' session, the update check of the day.
    void startupChecks();
    // The help window, at a topic (page#part; empty: the contents); the pages made from the program written first.
    class HelpView* showHelp(QString const& topic = QString());
    // commands.html and preferences.html written from the menus and the Preferences dialog.
    void writeHelpPages();
    // The topic of a widget (the action picked in an open menu first); and the words What's This shows for it.
    QString contextTopic(QWidget* widget) const;
    QString whatsThisFor(QWidget* widget) const;
    // Check for Updates against a feed (empty: links.conf's); `quiet`: said only when there is one. Whether one was
    // found; `message` says what was found or what went wrong. The release found is kept for Show Latest News.
    bool checkForUpdates(QUrl const& feed = QUrl(), bool quiet = false, QString* message = nullptr);
    QString latestNews() const;

    // The file a new version of `path` is saved as: name_v2, name_v3 ...
    static QString nextVersionPath(QString const& path);
    // Saves a copy of the scene beside it; false for a scene never saved.
    bool backupScene(QString* madePath);

    // ---- bringing things in and writing things out (the dialogs call these) ----------------
    struct ImageImport {
        bool svgStrokes = false;
        QStringList files;
        bool newLayer = true;       // else onto the current layer, from the current frame
        QString layerName;          // of the new layer; empty: the name of the first file
        bool fit = true;            // made to fit the frame; else at its own size, in the middle
        bool pan = false;           // (with fit) made to fill the frame instead: what does not fit hangs over, to pan across
        QColor paper = QColor(255, 255, 255);   // traced in colour: the colour left out as paper (invalid: none is)
        bool vectorize = false;     // the dark parts become painted shapes; else the picture is kept as a bitmap
        int threshold = 128;        // how dark is dark (0..255)
        bool centreLines = false;   // (vectorising in black and white) lines down the middle of the strokes, not shapes round them
        int colourArtThreshold = 0; // (vectorising in black and white) tones darker than this % of white but not line, traced onto the Colour Art (0: none)
        int smoothPasses = 0;       // (vectorising in black and white) times the traced line art is smoothed
        int colours = 0;            // when vectorising: 0 for black and white, else flat shapes of at most this many colours
        bool linked = false;        // read from the file each time, not kept in the scene
        int hold = 1;               // frames each picture is shown for
        bool convertColour = false; // Convert Image Colour Space on Import: the pictures read in `sourceSpace`
        QString sourceSpace;        // empty: the file's own profile (else sRGB)
        bool psdLayers = false;     // Photoshop files onto new layers: each of their layers a layer of its own, their groups groups
        bool byFilenames = false;   // Create Layer(s) Based on Filenames: files named alike (walk-1, walk-2) onto a layer of that name each
        QString vectorOptions;      // when vectorising: a line of Vectorization Parameters to do it with (empty: the choices above)
    };
    // The files sorted into runs by name, the number at the end left out: walk-1.png, walk-2.png -> "walk".
    static QVector<QPair<QString, QStringList>> filesByName(QStringList const& files);
    // Vectorising: the line of options kept (Vectorization Parameters, else the style chosen in the preferences); a
    // drawing's pictures made vector art with a line of options (false: none was); the pictures of the drawings selected in
    // the Timeline vectorised, as one step (how many drawings; -1 when the line cannot be read, with `error`).
    static QString vectorizeOptionsLine();
    static bool vectorizeDrawing(Drawing& drawing, QString const& line, QColor const& colour, int swatch, QStringList* notes = nullptr);
    int vectorizeSelectedDrawings(QString const& line, QString* error = nullptr);
    // Scanned pages put into the current layer from the current cell as the scan settings say (each processed, then kept
    // as a bitmap or vectorised; a new drawing, or over the one on the cell); how many.  `error`: what went wrong.
    int scanPages(QStringList const& pages, ScanSettings const& settings, QString const& name, QString* error = nullptr);
    // A sprite sheet cut into drawings on a new layer: so many across and down (0: found from the transparent gaps
    // between them), `count` of them (0: all); the layer, or -1.
    int importSpriteSheet(QString const& file, int across, int down, int count, QString* error = nullptr);
    // A PDF or Illustrator file's artwork as vector drawings: a drawing for each page, or (`separateLayers`) a layer for
    // each of its layers; the first layer made, or -1.
    int importPdf(QString const& file, bool separateLayers, QString* error = nullptr);
    // The Flash movie Test SWF Movie plays (its path; empty on failure, with `error`).
    QString previewSwf(QString* error = nullptr);
    // Export CSV: the exposure sheet as comma-separated values (a row a frame, a column a drawing layer).
    static QByteArray xsheetCsv(Scene const& scene);
    // ---- the Library ------------------------------------------------------------------------
    // The layers selected in the Timeline (with everything attached to them), over the frames
    // selected - or the whole scene when no frames are - written as a template file.
    bool saveTemplate(QString const& path, QString* error);
    int insertTemplate(QString const& path, int frame, QString* error);
    // The template put in as a symbol (its layers in the symbol, one layer showing it); that layer, or -1.
    int insertTemplateAsSymbol(QString const& path, int frame, QString* error);
    int pasteTemplateSpecial(QString const& path, int frame, bool onto, bool drawings, bool keys, bool extend, QString* error);
    // Library > Paste Special...: the window that asks how.
    void onTemplatePasteSpecial(QString const& path);
    QString recordForPlay(QString* error);
    class LibraryView* library() const { return m_library; }
    QStringList sceneFiles(bool missingOnly) const;
    void applyPreferences();
    // The Camera view made to show a scene just made or opened, as the preferences say (fitted, or at its own size).
    void placeCameraView();
    int addDrawingLayer(QString const& name, bool wholeScene);
    QWidget* planningPanel(QWidget* view, std::function<void(bool)> const& showCamera, std::function<void()> const& resetView);
    int autoSaveMinutes() const { return m_autoSaveMinutes; }
    // The view in the middle (Camera / Drawing) out in a window of its own, and back into the middle.
    void setCameraFloating(bool floating);
    bool cameraFloating() const { return m_cameraWindow != nullptr; }
    void setCameraDocked(Qt::DockWidgetArea area, bool tabbed = false);
    Qt::DockWidgetArea cameraDockArea() const;
    // Shown at all: Close View hides it, Windows > Camera brings it back.
    void setCameraShown(bool shown);
    bool cameraShown() const { return cameraFloating() || m_cameraDock || !m_middleCollapsed; }
    int addReferences(QStringList const& files);
    // Returns the layer they went to, or -1 with a message.
    int importImages(ImageImport const& options, QString* error);
    // Where a scene saved at `path` goes so that it has a folder of its own (named as it is); and, for a scene opened from an older single file, the offer to make it one.
    static QString sceneFolderPath(QString const& path);
    void offerSceneFolder();
    // A Photoshop file's layers as layers of the scene, in a group named after it; the index of the group, or -1 with `error` set.
    int importPsdLayers(ImageImport const& options, QString const& file, QString* error);
    int importMovie(QString const& path, QString* error);
    struct ImageExport {
        QString folder;
        QString name;               // files are name_0001.png ...
        QString format = QStringLiteral("png");
        int first = 0, last = -1;   // frames; -1: the last of the scene
        int percent = 100;          // of the scene's resolution
        bool preview = false;       // quick: no smoothing of edges
        bool layers = false;        // in a layered format, each layer of drawings apart too (Separated Layers)
        bool groupsAsLayers = false;    // ... and each group of layers one layer of the file, its layers together
        QString colourSpace;        // the files' colour space (empty: the working space; EXR: its linear form)
        int digits = 4;             // Suffix: the frame number in so many digits (01, 001, 0001, 00001)
        QSize size;                 // Width / Height of one's own (invalid: the scene's, by `percent`)
        int depth = 8;              // Depth (bits/channel): 8, or 16 where the format can hold it
        bool grey = false;          // Colours: in greys
        int quality = 92;           // Compression: how fine a lossy format keeps it (100: finest)
        // Stopped part of the way: the files it wrote taken away again ("All export files were removed").
        bool removeOnStop = true;
        QStringList* written = nullptr;     // told the files written
        QProgressDialog* progress = nullptr;    // told how many are done; its Cancel stops the render
        // Files there already: asked about (Overwrite, Overwrite All, Skip, Skip All, Cancel); for checks, the buttons
        // pressed in turn. Skipped frames count as written.
        QStringList overwriteAnswers;
    };
    // Returns how many were written; fewer than asked means it stopped, with a message.
    int exportImages(ImageExport const& options, QString* error);
    // File > Import / Export > Animation File: keyframes from / to an ATOM file (formats/anim/AtomAnimation.h), the result told
    // in the status bar (and, with a screen, a box saying Import Success, Import Warnings or Import Error). True when done.
    bool importAnimation(QString const& path, bool fields, double scale, QStringList* said = nullptr);
    bool exportAnimation(QString const& path, bool fields, double scale, bool overwrite, bool selectedOnly, QStringList* said = nullptr);
    // A frame of the scene on a page, as large as the page takes it.
    bool printFrame(QPrinter& printer, int frame);
    int fillSelection();
    int sequenceFill(int start, int increment, int hold, bool cycle);
    // The sound of the scene, mixed, as a WAV file.  False when there is none or it cannot be written.
    bool exportAudio(QString const& path, QString* error);

    int exportPresets(QString const& path) const;
    int importPresets(QString const& path);

    int detectLipSync(int soundLayer);
    // Preferences: the frames the detected mouth shapes are shown before they are heard.
    int lipSyncLead() const;
    // The same, from the words said (see LipSync::fromText); the text is kept for the next time.
    int lipSyncFromWords(int soundLayer, QString const& words);

signals:
    // The colour configuration in use was changed (Preferences > Colour Management).
    void colourConfigChanged();

public slots:
    void onActionCameraCone(bool on);
    // The Colour Editor, on the colour in hand (Palettes > Colour Editor, or a double click on a colour).
    void showColourEditor();
    // ---- File ----
    void onActionNewScene();
    void onActionOpenScene();
    bool onActionSave();
    bool onActionSaveAs();
    void onActionPreparePortableSceneCopy();
    // Edit Template: the Library's template chosen opened in the window to be changed (the scene put aside till it is closed);
    // Save writes it back into its file; Close Template Edition brings the scene back.
    void onActionEditTemplate();
    bool editTemplate(QString const& path, QString* error = nullptr);
    bool editingTemplate() const;
    QString editedTemplate() const;
    bool saveEditedTemplate(QString* error = nullptr, bool ask = true);
    bool onActionLeaveTemplateEdit();
    // Set Scale Factor (Library): every 3D model of the template chosen made bigger or smaller.
    void onActionTemplateScaleFactor();
    bool scaleTemplateModels(QString const& path, double factor, QString* error = nullptr);
    // Version Swapper Mode (Library): a template chosen there goes straight onto the layers of the same names.
    void swapTemplateVersion(QString const& path);
    // The templates of the Library's folders (and the folders in them) listed in the Node Library; none when the preference is off.
    QStringList nodeLibraryTemplates() const;
    // Library > Replace Drawing: the picture file in place of the current drawing (fitted to the frame); then the layer can be
    // renamed after the file - `rename` -1 asks, 0 no, 1 yes.
    bool replaceDrawingFromLibrary(QString const& path, int rename = -1, QString* error = nullptr);
    void onActionExportFrames();
    void onActionExportMovie();
    void onActionImportSound();
    void onActionMoveSoundHere();
    // Sound: the Sound Editor of the sound layer, Split Sound Clip and Insert Silent Cells on the current frame.
    void onActionSoundEditor();
    SoundEditor* openSoundEditor(int layer);
    void onActionSplitSoundClip();
    void onActionInsertSilentCells();
    // Import Sound Clip: a file added to a sound layer at the current frame; the clip's place, or -1 with a message.
    int importSoundClip(int layer, QString const& path, QString* error);
    void playSoundLayer(int layer, int frame);
    void onShowRecent(QMenu* menu);

    // ---- Edit ----
    void onActionUndo();
    void onActionRedo();
    void onActionEditShortcuts();

    // ---- View / Windows ----
    void onActionToggleFullScreen(bool on);
    void onActionRestoreDefaultWorkspace();
    void onShowWorkspaces(QMenu* menu);
    void onActionSaveWorkspaceAs();
    void onActionDeleteWorkspace();
    void onActionSaveWorkspace();
    void onActionWorkspaceManager();
    void onShowToolbars(QMenu* menu);
    void onShowWindows(QMenu* menu);
    void onActionFindToolsAndViews();
    void onShowCameras(QMenu* menu);
    // Timeline: Link Layer (a layer that follows nothing put under the current one) and Unlink Layer (one of those under it let go).
    void onShowLinkLayer(QMenu* menu);
    // Timeline > Drawings: Merge Selected Drawings (the frames selected, or the merge range set), and setting that range.
    void onActionMergeSelectedDrawings();
    // Delete Special: of the cells selected, the exposure and/or the timed values (keyframes).
    void onActionDeleteSpecial();
    void onActionMergeRangeStart();
    void onActionMergeRangeEnd();
    void onShowUnlinkLayer(QMenu* menu);
    void onActionResetAllExceptZ();
    void onActionSet3DAnimationTiming();
    void onActionSnapshot3D();
    void onActionUpdate3DModelPosition();
    void set3DAnimationTiming(int layer, int first, int hold);
    // 3D Model Settings: the model's own turn, scaling, camera, light and toon shading, seen as they are changed.
    void onActionModel3DSettings();
    // Fit Model to View: each model of the layer in the middle of the camera frame, filling it.
    void onActionFitModelToView();
    // Render 3D Model: the model drawn, frame by frame, on a bitmap layer of its own (the model layer hidden).
    void onActionRender3DModelToBitmap();

    // ---- Play ----
    void onActionTogglePlayback();
    void onActionPlayForward();
    void onActionPlayBackward();
    void onActionJogForward();
    void onActionJogBackward();
    void onActionShuttleForward();
    void onActionShuttleBackward();
    void onActionShuttleReset();
    void onActionToggleLoop(bool on) { m_loop = on; }
    void onActionEnablePlayback(QString const& which);
    void onActionTogglePlanningPlayback();
    void onActionCreateStampFromDrawings();
    // Edit > Symbol.
    void onActionCreateSymbol();
    void onActionCreateEmptySymbol();
    void onActionInsertSymbol();
    void onActionEditSymbol();
    void onActionLeaveSymbol();
    // Inside a symbol: the frame of the scene around it, a step back or on - the symbol shown at the frame it shows there.
    void onActionGlobalFrame(QString const& way);
    // File > Export > Layout Image: the frame as it is, every layer or those selected in the Timeline, written to a picture file.
    void onActionExportLayoutImage();
    // File > Export > Publish for Game Engine: the frames packed in one picture (a sprite sheet) with a JSON file saying where each is.
    void onActionPublishGameEngine();
    bool publishSpriteSheet(QString const& path, int percent, QString* error, bool xml = false, bool anchor = true);
    void onActionExportLayoutImageFromSelection();
    bool exportLayoutImage(QString const& path, bool selectedOnly, QString* error);
    // File > Export > Drawings: each drawing of the layers as a picture of its own (PNG) or as lines (SVG), named layer-drawing.
    void onActionExportDrawings();
    int exportDrawings(QString const& folder, QVector<int> const& layers, QString const& format, QString* error);
    void onActionDuplicateSymbol();
    void onActionCloneLayer();
    void onActionCloneLayerTiming();
    void onActionInsertControlPoint();
    void onActionConvertToSplitPosition();
    void onActionConvertToPathPosition();
    void onActionInsertPositionKeyframe();
    void onActionFlipScale(QString const& axis);
    void onActionStopMotionMode(bool on);
    void onActionSnapKeyframe(bool on);
    void onActionToggleLineCurve();
    void onActionSelectPathPoint(QString const& which);
    void onActionSelectionKeyframes(QString const& what);
    void onActionCaptureMotion();
    void onActionColumnProperties();
    void onShowDisplays(QMenu* menu);
    // Runs a script kept by the Script Editor, by name.
    void runScript(QString const& name);
    void autoLipSyncFor(int sound);
    void setMouthShapeFor(int sound, QString const& shape);
    // Map Lip-Sync for one sound layer: the window that asks which drawings are the mouths, and the mapping.
    bool mapLipSyncFor(int sound, SoundEditor* editor = nullptr);
    void setDrawingWindowShown(bool on);
    // What a workspace keeps besides the panels: whether the Camera view floats, and the Drawing window, and where they are.
    void saveWorkspaceExtras(QString const& name, bool withCameraPlacement = true);
    int renderWrites(QString* error, QProgressDialog* progress = nullptr);
    // Where a write output's images or movie go: its folder or file (`path`), from the scene file's folder when not written in full.
    QString writeFolder(QString const& path) const;
    void onActionRenderWrites();
    // Scene > Write Outputs...: the outputs listed, to add to, change and take away.
    void onActionWriteOutputs();
    void loadWorkspaceExtras(QString const& name);
    class Canvas* drawingWindowView() const;
    // The shortcuts and Scripts toolbar buttons the scripts were given.
    void refreshScriptCommands();
    void onActionOpenPreviewManager();
    void onActionOpenPlayback();
    void onActionPreviewToPlayback();
    // Camera and scene planning views: hide the selected layers from them, or show again all that were hidden.
    void onActionHideSelectedInViews();
    void onActionShowHiddenInViews();
    void refreshViewHidden();
    void onActionRenderPreview();
    void onShowScripts(QMenu* menu);
    void onActionAutoRender(bool on);
    void onActionRecalculateAll();
    void onActionCancelPreviewRender();
    // View: Normal View or Render View; the Render View's rendering; the Camera view's time limits.
    void onActionCameraViewMode(QString const& mode);
    void onActionRenderCurrentFrame();
    void onActionCompareCameraFrames();
    void onActionCompareStoryboardRevisions();
    void addCameraRegistrationGuideMenu(QMenu& options);
    QString cameraRegistrationGuideBlock() const;
    void onActionViewAutoRender(bool on);
    void onActionProgressiveRender(bool on);
    void onActionViewTimeoutOff(bool on);
    // Scene > Render > Auto Render Write: frames the Render View renders are written by the write outputs too.
    void onActionAutoRenderWrite(bool on);
    void writeRenderedFrame(int frame, QImage const& image);
    void onActionMakeCloneIndependent();
    void onActionAddSyncedLayer();
    void onActionSyncLayerWith();
    void onActionExpandSymbol();
    // Expand Selected Symbols in Groups: each selected symbol layer a group holding copies of its layers.
    void onActionExpandSymbolInGroups();
    int expandSelectedSymbols(bool inGroups);
    // Insert > Create Empty Symbol in Library: a new symbol no layer shows yet, picked in the Library.
    void onActionCreateEmptySymbolInLibrary();
    // Create Symbol from Drawing Selection: the art selected in the Camera view made a symbol, on a layer above.
    void onActionCreateSymbolFromSelection();
    // Copy Pivot to Parent Symbol: inside a symbol, the current layer's pivot given to the layers outside that show the symbol.
    void onActionCopyPivotToParentSymbol();
    // The Library's symbols: put in on a new layer, renamed, copied, deleted (with every layer that shows them).
    int insertLibrarySymbol(int id);
    bool renameLibrarySymbol(int id, QString const& name);
    int copyLibrarySymbol(int id);
    int deleteLibrarySymbol(int id, bool ask);
    // The editing stack: leave symbols until `depth` symbols are gone into (0: the top scene).
    void leaveSymbolsTo(int depth);
    bool playsIn(QString const& which) const { return m_playViews.contains(which); }
    void onActionToggleSound(bool on) { m_soundOn = on; }
    void onActionFirstFrame();
    void onActionPreviousFrame() { stepFrameFromAction(-1); }
    void onActionNextFrame() { stepFrameFromAction(+1); }
    void onActionLastFrame();
    void onActionGotoFrame();
    void onActionPlaybackStartFrame();
    void onActionCloseScene();
    void onActionCreateTemplate();
    void onActionInsertTemplate();
    void onActionUngroupLayers();
    void onActionMoveToParentGroup();
    void onActionPreferences();
    void onActionCheckFiles();
    void onActionElementManager();
    void onActionStopPlayback() { stop(); }
    void onActionPlaybackSpeed();
    void onActionImportImages() { askImportImages(false); }
    void onActionLinkImages() { askImportImages(true); }
    // Pages scanned (the system's scanning dialog), then imported as images are.
    void onActionImportScanner();
    // A 3D model (Wavefront OBJ) on a layer of its own - several files: one a frame, a 3D animation.
    void onActionImport3DModel();
    // `files`: the models, one after the other; returns the layer, or -1 (`error` says why).
    int import3DModels(QStringList const& files, QString* error = nullptr);
public:
    // The scene database: a scene opened from it (at a version; 0 the current one), the rights to modify it got
    // (when someone else has them it is open to look at); saved back as a new version; the scene put into it.
    bool openFromDatabase(QString const& environment, QString const& job, QString const& scene, int version, QString* error = nullptr);
    int saveToDatabase(QString const& comment, QString* error = nullptr);
    bool addToDatabase(QString const& environment, QString const& job, QString const& name, QString* error = nullptr);
    // The rights the database scene's rights given up (when another scene is opened, or Eclipse closed).
    void leaveDatabaseScene();
    // Rights to modify the drawings shown on this frame by the layers selected (or all the scene's), got or released;
    // how many (-1: the scene is not from the database).  And the palettes'.
    int drawingRights(bool release, bool force, bool all);
    int paletteRights(bool release, bool force);
    QString databaseScene() const { return m_dbScene; }
    int databaseVersion() const { return m_dbVersion; }
    bool databaseReadOnly() const { return m_dbReadOnly; }
    // Storyboards and editing programs: an animatic (Final Cut Pro XML, EDL or OpenTimelineIO) brought in whole - its
    // shots, sound and markers, and pictures from `imageFolder` (an exported image sequence; empty: the clips' own
    // pictures) - the shots made (-1, with `error`); the storyboard written out as a timeline (by the file's suffix:
    // .edl, .otio, else Final Cut Pro XML) whose clips play `movie`; the storyboard printed with a PDF profile (empty: the
    // first); markers made from the shots, and shots from the markers (how many).
    int importAnimatic(QString const& path, QString const& imageFolder, QString* error = nullptr);
    bool exportTimeline(QString const& path, QString const& movie, QString* error = nullptr);
    bool exportStoryboardPdf(QString const& path, QString const& profileName, QString* error = nullptr);
    int shotsToMarkers();
    int shotsFromMarkers();
    // Where a layer's model is, how big, and its own look of it.
    struct ModelSettings {
        QPointF centre;
        double scale = 1.0;
        Model3D::Look look;
    };
    // The settings of the model drawing shown on `frame` (false: none there).
    bool modelSettings(int layer, int frame, ModelSettings& out) const;
    // Given to the model drawing shown on `frame`, or with `allInLayer` to each model of the layer (the layer's parts
    // hidden or moved are kept for each).
    bool setModelSettings(int layer, int frame, ModelSettings const& settings, bool allInLayer);
    void fitModelToView(int layer);
    // The new layer, or -1 (`error` says why).
    int render3DModelToBitmap(int layer, QString* error = nullptr);

public slots:
    void onActionImportMovie();
    void onActionImportReference();
    void onActionExportGif();
    void onActionExportOpenGLFrames() { askExportImages(true); }
    void onActionExportAudio();
    void onActionDeleteDrawing();
    void onActionRenameDrawing();
    void onActionRenameByFrame();
    void onActionMarkDrawing(QString const& as);
    bool onActionSaveNewVersion();
    void onActionBackupScene();
    void onActionSelectPreviousSibling() { stepSibling(+1); }
    void onActionSelectNextSibling() { stepSibling(-1); }
    void onActionResetAll();
    void onActionCreateSceneMarker();
    void onActionEditSceneMarker();
    void onActionDeleteSceneMarker();
    void onActionToggleLayerOnion();
    void onActionMergeLayers();
    void onActionPasteCycle();
    void onActionPasteReverse();
    void onActionPasteSpecial();
    void onActionPasteInPlace();
    void onActionCreateCycle();
    void onActionAddFramesAtStart();
    void onActionAddFramesAtEnd();
    void onActionAddFramesBeforeSelection();
    void onActionAddFramesAfterSelection();
    void onActionRemoveSelectedFrames();
    void onActionPreviousLayer() { stepLayer(-1); }
    void onActionNextLayer() { stepLayer(+1); }
    // Go to Previous / Next Column: the column of the Xsheet to the left or right of the current one.
    void onActionPreviousColumn() { stepColumn(-1); }
    void onActionNextColumn() { stepColumn(+1); }
    void stepColumn(int direction);
    void onActionPreviousColour() { stepColour(-1); }
    void onActionNextColour() { stepColour(+1); }
    void onActionPlaybackStopFrame();

    // ---- Insert / layers ----
    void onActionAddDrawingLayer();
    void onActionAddPeg();
    void onActionAddCamera();
    void onActionAddParentPeg();
    void onActionAddColourCard();
    void onActionAddGroup();
    void onActionAddBone();
    void onActionAddQuadmap();
    void onActionGroupSelection();
    void onActionDeleteLayer();
    void onActionRenameLayer();
    void onActionMoveLayerUp();
    void onActionMoveLayerDown();
    void onActionAttachTo();
    void onActionDetach();
    void onActionDuplicateLayer();
    void onActionLockLayer() { setLocked(true); }
    void onActionUnlockLayer() { setLocked(false); }
    void onActionLockAll();
    void onActionTagLayers(QString const& how);
    void onActionTimelineViewMode(QString const& mode);
    // File > Export > SWF: the scene as a Flash movie of vector shapes.
    void onActionExportSwf();
    // File > Import > SWF: a Flash movie, a layer on a peg for each depth of it (or its frames as the drawings of one layer).
    void onActionImportSwf();
    // The same, from a file; the layer made (the peg over them all, `asLayers`), or -1 (and why).
    int importSwf(QString const& path, QString* error = nullptr, bool asLayers = false, int* layers = nullptr, bool groups = false);
    // A Flash movie's layers on pegs saved as a template in the Library's folder: the template's file, or empty (and why).
    QString importSwfToLibrary(QString const& path, QString* error = nullptr, bool groups = false);
    // File > Import > FLA: each layer of a Flash document's main timeline as a layer, frame by frame.
    void onActionImportFla();
    // The same, from a file; how many layers were made, or -1 (and why).
    int importFla(QString const& path, QString* error = nullptr);
    void onActionSubstituteSameSet(QString const& direction);
    void onActionSubstituteLayer(QString const& direction);
    void onActionSetDrawingLayer();
    // Skins: a drawing layer applied to the whole scene or the layers selected, on all frames or those of a scene marker.
    void onActionSkins();
    // The layers selected (or the current one) that follow others: their driven poses made keyframes, the drivers gone.
    void onActionBakeDrivers();
    // Lock Timeline Ruler (on or off; kept with the preferences).
    void onActionLockTimelineRuler();
    void onActionTimelineShowKind(QString const& which);
    void onActionUnlockAll();
    void onActionLockAllOthers();
    void onActionToggleLayerEnabled();
    void onActionEnableAll();
    void onActionDisableAllOthers();
    void onActionToggleSolo();
    void onActionCollapseExpand();
    void onActionCollapseAll();
    void onActionExpandAll();
    void onActionChangeTrackColour();
    void onActionDefaultTrackColour();

    // ---- Scene ----
    void onActionSceneLength();
    void onActionSceneSettings();

    // ---- Drawing ----
    void onActionChooseTool(QString const& name);
    void onActionCreateEmptyDrawing();
    void onActionDuplicateDrawing();
    void onActionMakeHeldFramesIndependent();
    void onActionReplaceSelectedArtworkColour();
    void onActionPreviousDrawing() { stepDrawing(-1); }
    void onActionNextDrawing() { stepDrawing(+1); }
    void onActionExtendExposure();
    void onActionClearExposure();
    void onActionIncreaseExposure();
    void onActionDecreaseExposure();
    void onActionAddKeyExposure();
    void onActionRemoveKeyExposure();
    void onActionRemoveDuplicateKeyExposure();
    void onActionSetExposure(int length);
    void onActionInsertBlankCell();
    void onActionClearExposureAndPull();
    void onActionFillEmptyCells();

    // ---- Animation ----
    void onActionInsertKeyframe();
    void onActionDeleteKeyframe();
    void onActionSetMotionKeyframe();
    void onActionSetStopMotionKeyframe();
    void onActionGotoPreviousKeyframe() { stepKeyframe(-1); }
    void onActionGotoNextKeyframe() { stepKeyframe(+1); }
    void onActionResetTransformation();
    void onActionSubstitutePrevious();
    void onActionSubstituteNext();
    void onActionSelectParent();
    void onActionSelectChild();
    // Skipping effects: with the Node View's parenting followed, past effect nodes; otherwise as Select Parent and Select Child.
    void onActionSelectParentSkippingEffects();
    void onActionSelectChildSkippingEffects();
    // Animation > Select Group Content: what is in the current group layer, picked in the Timeline.
    void onActionSelectGroupContent();
    // File > Print Node View...: the Node View as it is at its level, on paper.
    void onActionPrintNodeView();
    void onActionNodeViewBookmarks();
    void onActionCompareNodeDisplays();
    void onActionWiredGroupRig(QString const& operation);
    // The Node View menu's switches made to show how the view is (they can be changed by its own keys too).
    void syncNodeViewChecks();
    // ---- attributes ----
    // Attribute bindings (a value of a layer following a value of another): one removed, all removed, one moved
    // to another attribute or layer, those to layers no longer in the scene taken away.
    void onActionRemoveAttributeBinding();
    void onActionRemoveAllAttributeBindings();
    void onActionReassignTargetAttributes();
    void onActionCleanAttributeBindings();
    bool reassignBinding(int fromLayer, int index, int toLayer, int toValue);
    // The values published on the groups selected taken off them; Publish Attribute Mode for Layer Properties.
    void onActionClearPublishedAttributes();
    void onActionPublishAttributeMode(bool on);
    // The attributes of the current layer described: names, keywords, types, animation, bindings.
    void onActionShowAttributeInformation();
    void showAttributeInformation(int layer);
public:
    // Set Properties on Many Layers: what is ticked, set on every layer selected (-1: left as each has it).
    struct ManyLayerProperties {
        int visible = -1, locked = -1, blend = -1, enable3d = -1, animatable = -1, flipHorizontal = -1, flipVertical = -1, clipping = -1;
        double opacity = -1.0;
    };
    int setPropertiesOnLayers(QVector<int> const& layers, ManyLayerProperties const& set);
    // The layers selected in the Timeline, or the current one.
    QVector<int> attributeLayers() const;

public slots:
    void onActionSetPropertiesOnManyLayers();
    // Compositing: the selected layers grouped with a composite; the Camera view showing the matte; an effect put on the current layer.
    void onActionGroupSelectionWithComposite();
    void onActionMatteView(bool on);
    void onActionToggleImageMatte();
    void onActionInsertEffect(QString const& type);
    // Every layer attached to the current one, and those attached to them: all picked together.
    void onActionSelectChildren();
    // The layers selected hidden; or shown, and every other one hidden - one step of undo each.
    void onActionHideSelection();
    void onActionShowSelectionHideOthers();
    // Morphing between the key drawing of the current cell and the next one of the layer.
    void onActionCreateMorphing();
    void onActionAutoLipSync();
    // The line that is said, typed: its words' mouth shapes laid over the stretches of speech in the sound.
    void onActionLipSyncFromWords();
    void onActionMapLipSync();
    void onActionClearLipSync();
    void onActionMouthShape(QString const& shape);
    void onActionRemoveDeformer();
    // Rigging > Deformation: rest position, Enable Deformation, Kinematic Output, Deformation Settings (influence, scale, lines).
    void onActionCopyPoseToRest();
    // Rigging > IK Constraints (and the Camera View menu): on the selected layers; Apply IK Constraints from the IK Keyframe.
    void onActionIkConstraint(QString const& which);
    // Rigging > Constraints: the layer's constraint (kind, anchors, settings, Active Value) and Transform Loop; baking.
    void onActionConstraintSettings();
    // Animation > Controllers: Apply to Controller, Bake Controller Positions / Bake from Controller (the controller chosen in
    // the Controllers view), Bake All Controllers, Clean Controllers, Show Controller Setup.
    void onActionControllerCommand(QString const& which);
    void onActionBakeConstraint(QString const& which);
    void onActionRemoveConstraint();
    void onActionApplyIkConstraints();
    void onActionSetIkKeyframe();
    // A deformation for each drawing: Set Transformation (its own chain), Default Transformation (the layer's), Convert to New
    // Drawing and Add Deformation Chain, and Transformation Names (the drawings that have one).
    void onActionSetTransformation();
    // Point deformers: Create Free Form Deformer ("lattice") / Create Mesh Warp ("mesh"), their settings, and removing them.
    void onActionCreateLattice(QString const& which);
    bool createGridDeformer(int layer, int kind, int cols, int rows);
    void onActionPointDeformerSettings();
    void onActionRemovePointDeformer();
    // The Deform tool's commands: Apply (bake into this drawing), Copy the deformation on this frame, Paste it here (keyed),
    // Paste on Next Drawings (eased in over them).
    void onActionApplyDeformation();
    void onActionEditDeformPath();
    void onActionCopyDeformation();
    void onActionPasteDeformation();
    void onActionPasteDeformationNext();
    bool pasteDeformationNext(int count, double easeInPercent, double easeOutPercent);
    void onActionDefaultTransformation();
    void onActionConvertAddChain();
    void onActionTransformationNames();
    void onActionCopyRestToPose();
    void onActionToggleDeformation();
    void onActionAddKinematicOutput();
    void onActionDeformationSettings();
    void onActionConvertZoneToShape();
    // The settings of the deformer of `layer` shown in a dialog (bone `bone` chosen in it).
    void editDeformationSettings(int layer, int bone);
    // Insert > Point Kinematic Output: a peg following points of the deformed drawing (or, one chosen, its trackers changed).
    void onActionAddPointKinematicOutput();
    bool editPointKinematicOutput(int layer, bool make);
    void onActionCreateEnvelope();
    void onActionConvertDeformed();
    void onActionExportPresets();
    void onActionImportPresets();
    void onActionResetDeformer();
    void onActionDeleteMorphing();
    void onActionConvertMorphing();
    void onActionMorphingEase();
    // Morphing: Go to First/Previous/Next/Last Frame ("first", "previous", "next", "last"), Switch Between Morphing Key
    // Drawings, the hint the Morphing tool puts down ("contour", "zone", "pencil", "appearing", "vanishing", "delete"), Suggest
    // Hints, Hide Hints, Delete All Morphing Hints, Show Other Morphing Key Drawing, Insert Morphing Key Drawing, Replace
    // Morphing Length, Show/Hide Morphing Inspector.
    void onActionMorphGoTo(QString const& which);
    void onActionSwitchMorphKey();
    void onActionMorphHintMode(QString const& mode);
    void onActionSuggestHints();
    void onActionHideHints(bool hidden);
    void onActionDeleteMorphHints();
    void onActionShowOtherMorphKey(bool shown);
    void onActionInsertMorphKey();
    void onActionReplaceMorphLength();
    void onActionMorphInspector();
    // Vectorize Line Art in Selected Drawings...; Vectorization Parameters... (the settings kept for vectorising).
    void onActionVectorizeDrawings();
    void onActionVectorizationParameters();
    // Scanning: Scan New Drawing..., the options kept for it ("advance", "overwrite", "flip", "registration"), Scanning
    // Parameters..., Show Scan Information, Acquire from TWAIN; Import > Sprite Sheets..., Import > PDF / Illustrator...
    void onActionScanDrawing();
    void onActionScanOption(QString const& which);
    void onShowScanningMenu(QMenu* menu);
    void onActionScanningParameters();
    void onActionShowScanInfo(bool shown);
    // Show Particles as Dots: the particles drawn as dots in the Camera view (quicker); renders are not changed.
    void onActionShowParticlesAsDots(bool dots);
    // Help > Scripting Interface Documentation: the objects scripts see, and what each has.
    void onActionScriptingDocs();
    // ---- the scene database (File > Database) ----
    void onActionDatabaseManager();
    void onActionSaveToDatabase();
    void onActionUpdateDatabaseScene();
    void onActionDatabaseVersions();
    void onActionGetDrawingRights();
    void onActionReleaseDrawingRights();
    void onActionForceReleaseDrawingRights();
    void onActionGetPaletteRights();
    void onActionReleasePaletteRights();
    // Batch Rendering: the queue, and the scene added to it.
    void onActionRenderQueue();
    void onActionAddToRenderQueue();
    // ---- storyboards and editing programs ----
    void onActionImportAnimatic();
    void onActionPrepareStoryboardReferenceScene();
    void onActionExportTimeline(QString const& kind);
    void onActionStoryboardPdf();
    void onActionExportCaptions();
    void onActionShotsToMarkers();
    void onActionShotsFromMarkers();
    void onActionAcquireTwain();
    void onActionImportSpriteSheet();
    void onActionImportPdf();
    // File > Export > Transformations... and File > Import > Transformations...: the keyframes of the layers selected.
    void onActionExportTransformations();
    void onActionExportAnimation();
    void onActionImportAnimation();
    // Play > Test SWF Movie: the scene written as a Flash movie to a file of its own and opened in the player.
    void onActionPreviewSwf();
    void onActionExportCsv();
    void onActionImportTransformations();
    void onActionPrint();
    void onActionFillSelection();
    void onActionSequenceFill();
    void onActionHoldExposure();
    void onActionRedistributeExposureHolds();
    void onActionShiftTransformKeys();
    void onActionRigPoseShelf();
    void onActionSetExposureAsk();
    void onActionEasyFlip(bool on);
    void onActionInsertInbetween();
    void onActionSubstituteFrame(QString const& direction);
    void onActionGoToDrawing(QString const& which);
    bool cycleDialog(QString const& title, QString const& label, int least, int* times, int* kind);
    void onActionHoldCells(QString const& every);
    void onActionFillCellsRandomly();
    void onActionExtendExposureTo();
    void onActionExtendExposureToEnd();
    // Quick ease on the keyframes of the layers and frames selected: "in", "out", "both" or "none".
    void onActionSetEase(QString const& which);
    void onActionShowLayerProperties();
    // Editor...: the properties of the current layer shown, or put away again when they are in front.
    void onActionToggleEditor();
    // Node View > Select in Camera...: the next layer clicked in the Camera view is attached to (or cabled into) the node picked.
    void onActionSelectInCamera();
    // Pictures dropped on the Camera view: a layer each, centred where they were let go (one step to undo).
    int dropPicturesOnCamera(QStringList const& files, QPointF scenePos);
    void onActionShowMessageLog();
    void onActionDebugMode(bool on);
    bool debugMode() const { return m_debugMode; }
    void onActionHelp();
    void onActionSceneMarkerNote();
    void onActionSetEaseDialog();
    // Quick Ease (in and out), Quick Ease In, Quick Ease Out: 33 % on the keyframes selected.
    void onActionQuickEase(QString const& which);
    void onActionSetEaseMultiple();
    void onActionApplyEaseToSelection();
    void onActionVelocityEditor(bool on);
    // Function columns: the Xsheet's current value column sent to the Function view, its column in the Function Editor,
    // converted; a layer's function columns shown or hidden in the Xsheet.
    void onActionSendToFunctionView();
    void onActionOpenFunctionEditor();
    void onActionConvertFunction(QString const& how);
    void onActionFunctionColumnsTag(QString const& how);
    void onActionShareFunctions();
    void openFunctionEditor(int column);
    // The ease of the Set Ease for Multiple Parameters dialog given to the moves selected, for the kinds of value named.
    int easeSelection(QStringList const& kinds, QPointF leave, QPointF arrive);
    // The ease of the keyframes on the frames and layers selected (0 to 1 each; below 0: left as it is).  How many were changed.
    int setEaseOnSelection(double easeIn, double easeOut);
    bool applyBreakdown(double percent);
    void onActionMarkFrame(QString const& colour);
    void onActionLayerKeys(QString const& how);
    void onActionPasteSpecialAgain();
    void onActionEditExposurePreset();
    void onActionPasteModeExposure(bool on);
    void onActionPasteModeCycle();
    void onActionPasteMode(QString const& mode);
    void onActionEditPastePreset(QString const& which);
    // The Timeline's own commands (MainWindowTimeline.cpp).
    void onActionThumbnails(QString const& which);
    void onActionCentreOnSelection();
    void onActionNextViewMode();
    void onActionGotoFrameMark(QString const& which);
    void onShowTimelineLayerVisibility(QMenu* menu);
    void onActionEnableLayers(QString const& how);
    void onActionSoloMode();
    void onActionSelectSyncedLayers();
    void onActionUnsyncLayer();
    void onActionShowFunctions();
    void onActionShowManager();
    // Create Keyframes On / Create Steps On: a keyframe every `every` frames over the frames selected ("steps": each one held to the next).
    void onActionCreateKeysOn(QString const& kind);
    int createKeysOn(QVector<int> const& layers, int first, int last, int every, bool steps);
    void onActionRippleMarkers(bool on);
    void onActionOverwriteDrop(bool on);
    // The Xsheet view (MainWindowXsheet).
    void onActionXsheetGesturalDrag(bool on);
    void onActionXsheetInsertMode(bool on);
    void onActionXsheetView(QString const& what);
    void onActionXsheetColumnTypes();
    void onActionHideSelectedColumns();
    void onActionUnhideAllColumns();
    void onActionShowHiddenColumns();
    void onActionChangeColumnsColour();
    void onActionDefaultColumnsColour();
    void onActionSetColumnsWidth();
    void onActionDefaultColumnsWidth();
    void onActionAddColumns();
    void onActionAddDrawingColumn();
    void onActionAddAnnotationColumn();
    void onActionColumnEditor();
    void onActionAddSheetMarker();
    void onActionSheetMarkerColour(QString const& colour);
    void onActionDeleteSheetMarker();
    void onActionTempoMarks();
    void onActionAnnotation(QString const& what);
    void onActionPrintXsheet();
    void onActionXsheetPreview();
    // So many columns of a kind (Layer::Kind): 0 right of the current column, 1 left of it, 2 at the start, 3 at the end. The last added.
    int addXsheetColumns(int kind, QString const& name, int count, int where);
    void onActionLayerPrefixSuffix();
    void onActionDeleteSelectedDrawings();
    void onActionRenameWithPrefix();
    void onActionOnionLayers(QString const& which);
    void onActionOnionAdvanced(bool on);
    void onActionReference(QString const& what);
    void onActionDesk(QString const& how);
    void onActionDeskThumbnails(QString const& which);
    void syncDesk();
    void onActionShowReferenceView();
    // The current drawing as a picture, kept beside the scene, for the Reference view.
    QString referenceOfDrawing();
    void onActionOnionLinkSliders(bool on);
    void onActionTransformMode(QString const& mode);
    void onActionRenderAndPlay();
    void onActionMiniPlayback();
    void onActionRecordAndPlay();
    void onActionMiniPlaybackRange();
    void onActionKeyframeAndDuplicate();
    void onActionToggleSoundScrubbing(bool on) { m_scrub = on; }
    void onActionToggleWaveforms(bool on);
    // Turns the current layer over on the current frame (a keyframe with the scale reversed).
    void onActionFlipHorizontalAnimation();
    void onActionFlipVerticalAnimation();
    // The size in hand, kept under a name among the presets of the tool.
    void onActionNewToolPreset();
    void onActionManagePresets();
    // A preset of your own, more than its size: the tool and the colour it takes up, its icon, its shortcut, a script it runs and its texture.
    void onActionPresetDetails(QString const& kind, QString const& name);
    // Tool presets: colours they take up that are gone from the palettes, put back; how many.
    int onActionRecoverLostColours();
    // A preset of your own taken up (clicked, or by its shortcut): what its details say besides its size.
    void applyPresetDetails(QString const& kind, QString const& name);
    void refreshPresetShortcuts();
    // The size of the Brush, the Pencil or the Eraser, a step bigger ("up") or smaller ("down").
    void onActionChangeBrushSize(QString const& way);
    // Tool Preset Shortcut #n: the n-th preset of the tool in hand (as Tool Properties lists them) taken up.
    void onActionToolPreset(QString const& which);
    // The pen stabiliser off, or back on as it was.
    void onActionToggleStabilizer();
    // Snapping and Auto-Create Colour Art: as they were left last time, and kept as they are turned on or off.
    void rememberToggles();
    // How strongly the onion skin shows.
    void onActionTopLight();

    // ---- Help ----
    void onActionAbout();
    void onActionContextHelp();
    void onActionWhatsThis();
    void onActionGettingStarted();
    void onActionOnlineHelp();
    void onActionEclipseOnWeb();
    void onActionShowLatestNews();
    void onActionCheckForUpdates();
    void onActionShowReadMe();
    void onActionShowLicense();
    void onActionShowCredits();
    void onActionReportIssue();
    void onActionUsageStatistics();
    void onActionUsageTester();
    void onActionShowWelcome();

protected:
    void closeEvent(QCloseEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    int m_mergeStart = -1, m_mergeEnd = -1;  // Set Merge Range Start/End Frame
    void startCaptureMotion(int target, int first, int last, int countdown, int fps, int interval = 1, int smoothing = 0, bool hide = false);
public:
    // What Capture Motion keeps of what it recorded: evened out `smoothing` times, a keyframe every `interval` frames.
    static QVector<QPair<int, Pose>> capturedKeys(QVector<QPair<int, Pose>> poses, int interval, int smoothing);
private:
    // The Preferences dialog's pages, each made into the widgets it is read back from.
    void preferencesGeneral(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesCamera(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesSheet(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesSheetMore(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void saveSheetPreferences(struct PreferenceWidgets& w, class QSettings& s);
    void applySheetPreferences(class QSettings const& s, bool starting);
    void preferencesAnimation(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void saveAnimationPreferences(struct PreferenceWidgets& w, class QSettings& s);
    void applyAnimationPreferences(class QSettings const& s, bool starting);
    void preferencesAdvanced(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesTimeline(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesRender(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void applyRenderPreferences(class QSettings const& s);
    void preferencesColourManagement(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void saveColourPreferences(struct PreferenceWidgets& w, class QSettings& s);
    void applyColourPreferences(class QSettings const& s);
    void preferencesTools(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesNodeView(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void saveNodePreferences(struct PreferenceWidgets& w, class QSettings& s);
    void applyNodePreferences(class QSettings const& s);
    void preferencesOnion(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesSound(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesDrawing(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    static void applyLightTableAppearance(Canvas& view, class QSettings const& s);
    void preferencesColours(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void preferencesPalettes(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void savePalettePreferences(struct PreferenceWidgets& w, class QSettings& s);
    void preferencesTemplates(struct PreferenceWidgets& w, class QSettings& s, class QDialog& dialog);
    void saveTemplatePreferences(struct PreferenceWidgets& w, class QSettings& s);
    // Preferences > Templates: the colour round the Camera view while a template is edited.
    static QColor templateEditBorder();
    void createViews();
    SubstitutionPanel* createSubstitutionPanel(QWidget* host);
    // The parts of that: a view put in a panel of its own, and the views that take some making.
    QDockWidget* addView(QString const& title, QString const& name, QWidget* content, Qt::DockWidgetArea area);
    void createCameraView();
    void addCameraContactSheet(QWidget& context, QHBoxLayout& row);
    void createTimelineView();
    std::function<void(QMenu&)> createPlaybackRangesMenu(QDockWidget& dock);
    void addExposurePatterns(ViewTitleBar& bar, bool synchronized = false);
    QString exposurePatternsBlocker() const;
    void addStoryboardReferenceUpdate(ViewTitleBar& bar);
    void addRepeatPegCycle(ViewTitleBar& bar);
    void addDrawingTakes(ViewTitleBar& bar);
    void showDrawingTakes(QToolButton& button);
    int selectedRepeatPeg() const;
    void reviewRepeatPegCycle(QToolButton& button);
    int selectedStoryboardReference() const;
    void showStoryboardRevisionDialog(QToolButton* updateButton = nullptr);
    void createWindowsMenuViews();
    QWidget* createOnionSkinView();
    QWidget* createMessageLogView();
    QWidget* createSceneMarkersView();
    QWidget* createBreakdownView();
    void createToolbars();
    static QStringList builtinWorkspaces();
    // Arranges the views the way a workspace that comes with the program has them.
    void applyBuiltinWorkspace(QString const& name);
    bool restoreSavedDockLayout(QByteArray const& state);
    void loadWorkspace(QString const& name, bool deferClean = true);
    void toggleWorkspacePreview();
    bool restoreWorkspacePreview(bool restoreFocus = false);
    void showUsualToolbars(QString const& workspace);
    bool restoreProjectLayout(QJsonObject const& state, bool requireSavedLayout = false);
    void restoreProjectLayoutNavigation(QJsonObject const& state);
    // (`force`: even when workspaces are not saved by themselves - Save Workspace.)
    void saveCurrentWorkspace(bool force = false, QByteArray const& settledLayout = {});
    QByteArray expandedWorkspaceSnapshot(bool keepCameraPlacement = false);
    QByteArray liveWorkspaceFingerprint() const;
    struct ExplicitWorkspaceSnapshot {
        QString name;
        QByteArray expanded, liveFingerprint;
    };
    std::unique_ptr<ExplicitWorkspaceSnapshot> m_explicitWorkspaceSnapshot;
    // The arrangement as it was opened or last saved, to tell whether it has changed since.
    void markWorkspaceClean();
    QByteArray m_cleanWorkspace;
    enum class StartupWorkspaceSizing : unsigned char { None, AwaitNativeResize, KeepClean };
    StartupWorkspaceSizing m_startupWorkspaceSizing = StartupWorkspaceSizing::None;
    bool m_autoSaveWorkspace = true;
    bool m_restoreDrawingOnUndo = false;
    int m_autoSaveQuiet = 1;            // seconds without input before saving by itself
    QElapsedTimer m_lastInput;
    void autoSaveNow();
    // Undo / Redo, and with that preference, to the drawing it changed.
    void stepUndo(bool redo);
    void refreshWorkspaceBox();
    void refreshWorkspaceShelf();
    QDockWidget* dockOf(char const* objectName) const;
    // Brings the tabs across the top of every panel up to date with where the views are.
    void refreshViewTabs();
    enum Side { LeftSide, RightSide, TopSide, BottomSide, SideCount };
    void createCollapseArrows();
    void placeCollapseArrows();
    void placeBetweenArrows();
    void pressSide(int side, bool second);
    void pressBetween(int spot, bool second);
    bool restorePanelFold(QDockWidget* dock);
    void toggleSide(int side, bool keepSplit = false);
    void setMiddleCollapsed(bool collapsed, bool cameraStaysOut = false);
    void expandFoldedSides(bool keepSideSplits = false);
    void expandAllSides();
    class CollapseHandle* m_collapse[SideCount] = {nullptr, nullptr, nullptr, nullptr};
    QList<QDockWidget*> m_collapsed[SideCount];        // the panels a press hid, to bring back
    QList<QDockWidget*> m_collapsedFront[SideCount];   // and which of them were in front of their tabs
    using SideSplitLengths = std::array<QList<int>, SideCount>;
    SideSplitLengths m_splitLengthsBeforeFold;
    bool m_middleCollapsed = false;
    QWidget* m_cameraPanel = nullptr;      // the view in the middle, strip of tabs and all
    QWidget* m_cameraWindow = nullptr;     // the window it is in while it floats
    class QDockWidget* m_cameraDock = nullptr;     // the panel it is in while it is docked
    QHash<QDockWidget*, QSize> m_sizesBeforeMiddle;     // how big the panels were with the middle view there
    struct Fold {
        QList<QDockWidget*> docks, front;
        QDockWidget* anchor = nullptr;
        bool before = false;
        bool stacked = true;
        int size = 0, anchorSize = 0;       // how much room the two had along the way they lie
    };
    QList<Fold> m_folds;
    struct WorkspacePreview {
        QJsonObject state;
        QByteArray settledLayout;
        QList<QDockWidget*> docks, unplaced;
        QHash<QDockWidget*, QSize> middleSizes;
        SideSplitLengths sideSplits;
        QPointer<QWidget> focus;
        bool fittedCamera = false;
    };
    std::unique_ptr<WorkspacePreview> m_workspacePreview;
    // What each pair of arrows between panels stands for: two panels there to be seen, or a fold.
    struct BetweenSpot {
        QDockWidget* a = nullptr;
        QDockWidget* b = nullptr;
        int fold = -1;
    };
    QList<BetweenSpot> m_betweenSpots;
    QList<class CollapseHandle*> m_betweenHandles;
    bool m_collapsing = false;
    bool m_placePending = false;
    bool m_restoreWorkspacePending = false;
    // Marks the view that was clicked in last: it is outlined.
    void setActiveView(QWidget* frame);
    void updateTitle();
    void updateSymbolTrail();
    void updateSymbolFrameLabel();
    void updateStatus();
    // Greys out the commands that have nothing to act on just now.
    void updateActionStates();
    // Asks how many, then puts that many empty frames in before frame `at`.
    void addFrames(int at);
    void stepLayer(int direction);
    // (`files`: those to import, already chosen; none: they are asked for first.)
    void askImportImages(bool linked, QStringList const& files = {});
    QWidget* makeReferenceView();
    QListWidget* m_references = nullptr;
    // The frames an exposure command works on, for a layer.
    void cellRange(int layer, int* first, int* last) const;
public:
    int holdCells(int every);
    QVector<int> flipFrames() const;
    int deleteEmptyElements();
    bool fillCellsRandomly(int layer, int first, int last, int shortest, int longest, quint32 seed);
    bool extendExposureTo(int layer, int from, int to);
private:
    QListWidget* m_desk = nullptr;
    void createFlipToolbar();
    QSpinBox* m_flipSpeed = nullptr;
    QSpinBox* m_flipBefore = nullptr;
    QSpinBox* m_flipAfter = nullptr;
    QCheckBox* m_flipKeys = nullptr;
    QCheckBox* m_flipBreakdowns = nullptr;
    QCheckBox* m_flipInbetweens = nullptr;
    QTimer* m_flipTimer = nullptr;
    QVector<int> m_flipFrames;
    int m_flipAt = 0, m_flipWay = 1, m_flipLayer = 0, m_flipHome = 0;
    int m_deskThumbnails = 2;
    QWidget* createDeskView();
    class LibraryView* m_library = nullptr;
    class QToolBar* m_scriptBar = nullptr;     // Scripts: the buttons of the scripts put on it
    // (`onto`: put on the layers of the same names when the scene has them all - a drop on the cells of the Timeline.)
    void dropTemplate(QString const& path, int frame, bool onto = false);
    void askExportImages(bool preview);
    void exportMovieTo(QString const& path, struct MovieChoices const* choices = nullptr);
    void syncReferences();
    // The sound of one frame, heard.
    void playFrameSound(int frame);
    int m_envelopePoints = 8;      // how many points Create Envelope puts round a drawing
    // Paste Special as it was last asked for (Paste Special Again does the same without asking).
    Timeline::PasteOptions m_paste, m_pasteExposure, m_pasteAll, m_pasteKeys;
    // The paste mode: 0 all, 1 exposures only, 2 keyframes only; the All preset counts once it has been edited.
    int m_pasteMode = 0;
    bool m_pasteAllEdited = false;
    void setPasteMode(int mode);
    bool pasteDialog(Timeline::PasteOptions& options, QString const& title);
    bool m_envelopeOutline = true; // ... round the outline of the artwork itself, not the hull round it
    QStringList m_referenceFiles;
    // Brings a view up: back where it was, or as a tab behind Tool Properties.
    void showView(QDockWidget* dock);
    void stepSibling(int direction);
    void stepColour(int direction);
    // The exposure commands act on every layer of the block selected, from its first frame.
    void onExposure(QString const& text, std::function<void(int layer, int frame)> const& command);
    QVector<int> exposureLayers() const;
    int layer() const;
    int frame() const;
    // Says so and is true when the current layer shows no 3D model.
    bool refuseUnlessModel(QString const& what);
    // Floating panels and toolbars kept hidden until the window is first shown (see restoreWorkspace).
    QVector<QPointer<QWidget>> m_heldBack;
    // The ease last given with Set Ease for Multiple Parameters (Apply Ease to Selection gives it again).
    QPointF m_easeLeave{0.5, 0.0}, m_easeArrive{0.5, 1.0};
    QStringList m_easeKinds;
    QPointer<QWidget> m_velocityEditor;
    QPointer<SoundEditor> m_soundEditor;
    QPointer<QDialog> m_morphInspectorWindow;
    QPointer<MorphInspector> m_morphInspector;
    QWidget* m_symbolTrail = nullptr;
    std::shared_ptr<struct TemplateEditing> m_templateEdit;
    std::shared_ptr<Pose> m_copiedDeformation, m_copiedOwnDeformation;
    int m_ikKeyframe = 0;           // IK Keyframe: where Apply IK Constraints starts from     // Copy (the Deform tool): the deformers' pose kept to paste
    void setTemplateEditBorder(QColor const& colour);
public:
    // The border round the Camera view while a template is edited (invalid: none).
    QColor templateEditBorderShown() const;
private:     // while a template is being edited: the scene put aside
    QStringList m_symbolTrailShown;
    // Preferences: the Function Editors stay in front of the window.
    bool m_editorsOnTop = true;
    int m_appliedOutlinePreference = -1;
    int m_appliedBBoxPreference = -1;
    void connectFunctionColumns();
    // The value column the Xsheet is on (layer, value); value -1 when it is on a layer's own column.
    QPair<int, int> xsheetValueColumn() const;
    bool m_focusOnEnter = false;
    Q_INVOKABLE void shuttleStep();     // one tick of the shuttle

    bool saveTo(QString const& path);
    // True when it is fine to throw the current scene away (saved, or the user said so).
    bool confirmDiscard();
    bool hasSceneTextEditor() const;
    bool confirmDiscardForSceneOpen();
    bool checkSceneOpenText(QString* error = nullptr);
    void addRecent(QString const& path);

    void stop();
    void showFrameInStillViews();
    void advanceFrame();
    void stepFrame(int delta);
    void stepFrameFromAction(int delta);
    void stepDrawing(int direction);
    void stepKeyframe(int direction);
    void renameLayer(int layer);
    void createXsheetView();
    void connectXsheetToggles();
    void syncXsheetChecks();
    void refreshXsheetList();
    // The layers of the columns selected in the Xsheet (the current one when none).
    QVector<int> xsheetColumnLayers() const;
    void columnEditorNext();
    void setLocked(bool locked);
    void pickTrackColour(int layer);

    ActionManager* m_actions;
    Document* m_document;
    Canvas* m_canvas;
    Timeline* m_timeline;
    PalettePanel* m_palette = nullptr;
    ColourEditor* m_colourEditor = nullptr;
    QString m_path;
    QString m_dbEnvironment, m_dbJob, m_dbScene;
    int m_dbVersion = 0;
    bool m_dbReadOnly = false;
    bool m_openingFromDatabase = false;
    bool m_wiredGroupDialog = false;
    QList<QDockWidget*> m_docks;
    QList<ViewTitleBar*> m_titleBars;
    QWidget* m_activeView = nullptr;
    bool m_tabsStale = false;
    QList<QToolBar*> m_toolbars;   // those of the window itself, not of a view
    QString m_workspace = QStringLiteral("Default");
    bool m_persistWorkspaces = false;  // set once the saved arrangement has been restored
    QComboBox* m_workspaceBox = nullptr;
    WorkspaceShelf* m_workspaceShelf = nullptr;
    std::shared_ptr<WindowRigPoseShelf> m_rigPoseShelf;
    std::shared_ptr<WindowFrameComparison> m_frameComparison;
    std::shared_ptr<WindowDrawingTakes> m_drawingTakes;
    Xsheet* m_xsheet = nullptr;
    // Inside symbols: for each one entered, the cells of the layer showing it and the frame of the scene around it.
    struct GlobalFrame {
        QVector<int> cells;
        int frame = 0;
    };
    QVector<GlobalFrame> m_globalFrames;
    class QListWidget* m_xsheetList = nullptr;
    bool m_xsheetMirroring = false;     // the Xsheet is setting the Timeline's cell or block
    bool m_columnEditorNext = false;    // Column Properties opened as the Column Editor (with Apply/Next)
    LayerPanel* m_layerPanel = nullptr;
    NodeView* m_nodeView = nullptr;
    // Preferences > Node View: Select Parent and the rest go by the Node View's cables (a graph wired by hand), not the Timeline's.
    bool m_followNodeParenting = false;
    // Select in Camera: the node waiting for a layer (a graph node's id, or a layer's), and the prompt shown meanwhile.
    int m_cameraPickTarget = 0;
    bool m_cameraPickGraph = false;
    QPointer<QWidget> m_cameraPickPrompt;
    void finishSelectInCamera(int picked);
    SubstitutionPanel* m_substitution = nullptr;

    QTimer m_playTimer;
    bool m_loop = true;
    bool m_debugMode = false;
    bool m_preferencesForHelp = false;      // the Preferences dialog only made, for the help's page
    QString m_whatsThisTopic;               // the topic What's This last told of (F1 opens it)
    QString m_newsNotes;                    // the notes of a newer release Check for Updates found
    QString m_newsVersion;
    QStringList m_playViews;
    // Mini Playback: the few frames either side of one, over and over; what to go back to when it stops.
    bool m_mini = false;
    int m_miniFrame = 0, m_miniStart = 0, m_miniStop = -1;
    bool m_miniLoop = true;
    bool m_soundOn = true;
    bool m_scrub = false;           // a frame of sound is heard when the frame is changed by hand
    bool m_analogScrub=false;
    int m_scrubResponse=5,m_scrubDamping=10,m_scrubFrame=-1;
    double m_scrubVelocity=0;
    QElapsedTimer m_scrubClock;
    bool m_autoRenderWrite = false; // Scene > Render > Auto Render Write
    QVector<qint16> m_scrubMix;     // the sound of the scene for that; emptied when the scene changes
    QElapsedTimer m_playClock;
    int m_playFrom = 0;
    int m_playDirection = 1;
    qint64 m_playCycle = 0;
    bool m_playAdvancing = false, m_playHolding = false;
    QVector<qint16> m_playMix;
    SoundPlayer m_player;
    void startPlayingFrom(int frame);
    void playDirection(int direction);
    void changeShuttle(int direction);
    QSpinBox* m_frameBox = nullptr;
    QSpinBox* m_startBox = nullptr;
    QSpinBox* m_stopBox = nullptr;
    QComboBox* m_fpsBox = nullptr;
    QSlider* m_jog = nullptr;
    // The shuttle: held to one side it runs through the frames, the faster the further; let go, it springs back.
    QSlider* m_shuttle = nullptr;
    QTimer m_shuttleTimer;
    QElapsedTimer m_shuttleClock;
    double m_shuttleAt = 0.0;
    int m_playStart = 0;
    int m_autoSaveMinutes = 0;
    bool m_keepBackup = true;       // the file as it was kept beside it when a scene is saved over
    bool m_askAutoSave = false;     // saving by itself asks first
    int m_preroll = 0;              // play starts so many frames before the current one
    bool m_preferencesApplied = false;  // (what only sets how things start is set the first time only)
    QTimer m_autoSave;
    bool m_storyboardRangeBusy = false; // Do not autosave the open scene during a Storyboard range command's dialogs.
    bool m_reviewingTransformCycle = false; // Keep the review separate from the ordinary periodic save.
    bool m_reviewingDrawingTakes = false;
    bool m_reviewingExposurePatterns = false;
    bool m_reviewingCameraContactSheet = false;
    int m_playSpeed = 100;
    int m_loopPause = 0;        // ms the last frame is held before a loop plays again (Preferences)
    int m_playStop = -1;   // -1: the end of the scene, however long it gets
    class ElidedLabel* m_statusLabel = nullptr;   // the frame, and where the pointer is in fields
    class ElidedLabel* m_drawingLabel = nullptr;  // the drawing under the playhead: "Drawing-1", or "Drawing Empty Cell"
    class ElidedLabel* m_colourLabel = nullptr;   // the colour in hand, by name ...
    QLabel* m_colourPatch = nullptr;   // ... and a patch of it
    QPointF m_pointer;                 // where the pointer is over the Camera view, in fields
    bool m_pointerKnown = false;
    class QToolButton* m_zoomLabel = nullptr;   // in the strip under the Camera view
    class ElidedLabel* m_messageLabel = nullptr;  // the tool in use, or something the user should know (cut to the room there is)
    QString m_toolName;
    std::function<void()> m_refreshToolProperties;
    // "brush", "pencil" or "eraser" for the tools that have presets; else empty.
    QString presetKind() const;
};
