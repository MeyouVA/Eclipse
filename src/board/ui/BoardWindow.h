#pragma once

#include "EclipseExport.h"
#include "board/model/BoardDocument.h"
#include "board/model/BoardPackCache.h"

#include <QMainWindow>
#include <QPointer>
#include <optional>
#include <array>
#include <QImage>

class ActionManager;
class BoardCaptions;
class BoardLayers;
class ObjectsPanel;
class BoardLibrary;
class BoardPlayback;
class BoardStage;
class BoardThumbnails;
class BoardTimeline;
class QDockWidget;
class QLabel;
class QPushButton;
class QMenu;
class QListView;
class QPersistentModelIndex;
class QPlainTextEdit;
class QTabWidget;
class QTimer;
class QToolBar;
class QToolButton;

class ECLIPSE_BOARD_UI_API BoardWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit BoardWindow(QWidget* parent = nullptr);
    bool openProject(QString const& path);
    bool openProject(QString const& path, bool* viewed);

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private slots:
    void showWelcome();
    void chooseProject();
    void showRecent(QMenu* menu);
    void restoreDefaultLayout();
    void switchWorkspace(QString const& name);
    void toggleWorkspacePreview();
    void editPreferences();
    void editShortcuts();
    void saveProject();
    void saveProjectAs();
    void saveNewVersion();
    void convertLegacyProject();
    void cleanProjectArtwork();
    void restoreRecoveredAssets();
    void archiveProject(QString const& operation);
    void restoreArchive();
    void transferProject(QString const& operation);
    void closeProject();
    void regenerateThumbnails();
    void editProjectSettings();
    void undo();
    void redo();
    void editArrangement(QString const& operation);
    void populateMovePanelSceneMenu(QMenu* menu);
    void editSceneDetails(QString const& operation);
    void renamePanel();
    void lockSceneNames(bool locked);
    void chooseStageTool(QString const& tool);
    void fitStage();
    void zoomStage(QString const& direction);
    void populateLayerMenu(QMenu* menu);
    void showBoardView(QString const& view);
    void editCaptionFields(QString const& operation);
    void updateCaptionsCsv();
    void findInCaptions();
    void useTransport(QString const& operation);
    void loopPlayback(bool enabled);
    void editTiming(QString const& operation);
    void editSound(QString const& operation);
    void showSoundtrackSlip();
    void importBoardImages(QString const& operation);
    void exportBoardFrame();
    void exportBoard(QString const& operation);
    void editCamera(QString const& operation);
    void showCameraPoseLibrary();
    void showCameraPreview(bool show);
    void showCameraGuide(bool show);
    void stageView(QString const& command);
    void mirrorStage(bool mirrored);
    void toggleBoardView(QString const& view);
    void populateToolbarMenu(QMenu* menu);
    void collapseViews(QString const& region);

private:
    QString captionBatchEditBlock() const;
    void showCaptionReplacePreview(QPushButton& source, QLabel& finderStatus, QString const& find,
                                   QString const& replacement, Qt::CaseSensitivity sensitivity);
    QString cameraMoveEditorBlock() const;
    void showCameraMoveMenu(QPoint const& point);
    void showCameraMoveShelf();
    struct ProjectLeave {
        QPointer<QPlainTextEdit> editor;
        int revision = -1;
        QObject scope;
        bool matches(QPlainTextEdit const* current) const;
    };
    std::optional<bool> viewUnwritableProject(QString const& path);
    bool loadProject(QString const& path, ProjectLeave const* leave = nullptr);
    bool loadPack(QString const& pack, ProjectLeave const* leave = nullptr);
    bool settlePack(BoardPackCache::Entry* drop = nullptr);
    void dropPackCache(BoardPackCache::Entry const& entry);
    void savePacked(QString const& destination);
    void offerPackRecovery();
    void offerLegacyConversion(QString const& path);
    void offerProjectRecovery(QString const& path);
    bool restoreMissingArtwork(QString const& path, QString& error, ProjectLeave const* leave);
    bool saveChanges();
    enum class DraftSaveDestination { StandardCopy, PackedCopy, NumberedCopy, CurrentPack };
    void saveWithStageDraft(DraftSaveDestination destination);
    bool saveProjectCopy(QString const& path, BoardDocument::CopyDraft const* draft = nullptr);
    void extractScenes(bool split);
    void insertScenes(bool append);
    void rememberProjectPath();
    bool confirmDiscard(ProjectLeave& leave);
    bool validProjectLeave(ProjectLeave const& leave);
    bool canSaveNewVersion() const;
    static QString numberedVersionHint();
    void updateNumberedVersionAction();
    void updateProjectState();
    void buildWorkspace();
    void buildViewMenus();
    void revealView(QString const& view, bool focus);
    bool canHideOverviewStage() const;
    void hideOverviewStage();
    QDockWidget* dockFor(QString const& view) const;
    bool dockInRegion(QDockWidget* dock, bool side) const;
    BoardView viewForSave() const;
    void storeView();
    void restoreView();
    void syncViewActions();
    void clearCollapsed();
    void sizeReferenceLayout();
    void sizeDefaultLayoutSoon();
    QRect availableClientArea() const;
    void fitRestoredWindow();
    void updateCaptionHeaderForWorkArea();
    void setCaptionHeaderCompact(bool compact);
    void loadWorkspaceSettings();
    bool saveWorkspaceSettings();
    bool restoreWorkspacePreview(bool restoreStageView = true);
    void syncWorkspacePreviewAction();
    void buildWorkspaceToolbar(QToolBar* toolbar);
    void updateWorkspaceButton();
    void loadWorkspace(bool startingUp = false);
    void applyWorkspacePreset(bool resetDockLayout = true);
    void applyPreferences();
    int defaultPanelFrames(double fps) const;
    void refreshWorkspace();
    bool preparePanelNavigation(int shot, int panel);
    void selectPanel(int shot, int panel, bool fit = false, bool syncTiming = true, bool keepLayer = false);
    void updatePanelActions();
    bool canMoveCurrentPanel(int direction) const;
    void moveCurrentPanel(int direction);
    std::optional<QPair<int, int>> adjacentSceneDestination(int direction) const;
    bool panelSceneMoveEditPending() const;
    void movePanelToAdjacentScene(QPair<int, int> source, QPair<int, int> destination);
    bool panelEditInProgress() const;
    void showPanelContext(int shot, int panel, QPersistentModelIndex const& target, QPoint const& anchor);
    void showOutlineContext(QModelIndex const& index, QPoint const& anchor);
    void dismissPanelMenus();
    enum class PanelDropState { NoMove, Playing, Editing, Ready };
    PanelDropState panelDropState(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after, bool wholeScene) const;
    void dropPanel(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after, bool wholeScene);
    void buildTimeline();
    void showPanelReview(QWidget* source);
    void showAlternateCut(QWidget& source, QWidget* previousFocus);
    void showIllustratedReviewMenu(QWidget* source);
    void showPlaybackFrame(int frame);
    void updatePlaybackActions();
    void navigateBoard(QString const& operation);
    void buildCameraPoseButton();
    void buildPanelComparisonControls();
    void buildPanelTrayControls();
    void buildCutBoundaryControl();
    void showCutBoundary(QWidget& source);
    QString cutEditBlock() const;
    void showSoundtrackWavMenu(QWidget* source);
    void showSoundtrackWavExport(QWidget& source);
    void showSoundtrackWavMessage(QWidget& source, QString const& text);
    QString soundtrackWavBlock() const;
    void showSceneTimingPass(QWidget& source);
    QString panelTrayEditBlock(bool artworkHistory = false) const;
    void showPanelTray(QWidget& source);
    void showPanelComparison(QWidget& source);
    void updateCameraActions();
    void importBoardSound(bool relink);
    ActionManager* m_actions;
    BoardDocument m_document;
    QTimer* m_recoveryTimer = nullptr;
    bool m_exportingPackedPictures = false;
    bool m_preparingEditableCut = false;
    QByteArray m_defaultLayout;
    BoardStage* m_stage = nullptr;
    BoardThumbnails* m_thumbnails = nullptr;
    BoardCaptions* m_captions = nullptr;
    BoardLayers* m_layers = nullptr;
    BoardLibrary* m_library = nullptr;
    BoardTimeline* m_timeline = nullptr;
    BoardPlayback* m_playback = nullptr;
    QDockWidget* m_thumbnailDock = nullptr;
    QDockWidget* m_captionDock = nullptr;
    QDockWidget* m_layerDock = nullptr;
    QDockWidget* m_objectsDock = nullptr;
    ObjectsPanel* m_objects = nullptr;
    QDockWidget* m_timelineDock = nullptr;
    QTabWidget* m_inspectorTabs = nullptr;
    QListView* m_outline = nullptr;
    QWidget* m_toolProperties = nullptr;
    struct CollapsedViews {
        QList<QDockWidget*> docks;
        QList<QDockWidget*> frontTabs;
    };
    struct WorkspacePreview {
        QByteArray layout;
        QByteArray geometry;
        QString projectPath;
        BoardView stageView;
        QString timelineStyle;
        CollapsedViews side;
        CollapsedViews bottom;
        int timelineMinimum;
        int inspectorPage;
        bool stageHidden;
        bool thumbnailsVertical;
        bool sizeDefaultOnMaximize;
    };
    CollapsedViews m_collapsedSide;
    CollapsedViews m_collapsedBottom;
    std::optional<WorkspacePreview> m_workspacePreview;
    bool m_cameraPreview = false;
    struct CameraPosePreset {
        QString name;
        QSize format;
        BoardCameraPose pose;
    };
    QVector<CameraPosePreset> m_cameraPosePresets;
    QToolButton* m_cameraPoseButton = nullptr;
    struct CameraMovePreset {
        QString name;
        QString origin;
        BoardCameraMove move;
        quint64 serial;
    };
    QVector<CameraMovePreset> m_cameraMovePresets;
    quint64 m_nextCameraMove = 0;
    bool m_cameraMoveShelfOpen = false;
    bool m_timingPassAuditionOpen = false;
    struct PanelSnapshot {
        QImage image;
        QString identity;
        QString timing;
        QString note;
    };
    std::array<PanelSnapshot, 2> m_panelSnapshots;
    bool m_comparingPanels = false;
    struct TrayPanel {
        BoardPanel panel;
        QString identity;
        QString state;
        QSize format;
        double fps;
        qint64 weight;
        quint64 serial;
        quint64 projectSession;
        QString projectPath;
        QString packPath;
        QImage preview;
    };
    QVector<TrayPanel> m_panelTray;
    quint64 m_nextTraySerial = 0;
    quint64 m_panelTrayProjectSession = 0;
    bool m_usingPanelTray = false;
    bool m_customPanelNames = false;
    bool m_exporting = false;
    bool m_sizeDefaultOnMaximize = false;
    enum class InitialGeometry : unsigned char { Default, Restored, AwaitingPaint, Handled };
    InitialGeometry m_initialGeometry = InitialGeometry::Default;
    bool m_compactHorizontalHeader = false;
    QString m_workspace = QStringLiteral("horizontal");
    QPair<int, int> m_selected{-1, -1};
    bool m_browsingThumbnailsDuringReview = false;
    bool m_browsingOutlineDuringReview = false;
    std::optional<int> m_followedPanelOffset;
};
