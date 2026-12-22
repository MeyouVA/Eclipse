#pragma once

#include "board/model/BoardProject.h"

#include <QObject>
#include <QSet>
#include <QUndoStack>
#include <memory>
#include <optional>

class QLockFile;
namespace BoardPackedPicture { struct Proof; }
namespace BoardProjectFolder { struct Published; }
namespace BoardReviewExchange { struct Packet; struct Preview; }

class ECLIPSE_BOARD_MODEL_API BoardDocument : public QObject {
    Q_OBJECT
public:
    explicit BoardDocument(QObject* parent = nullptr);
    ~BoardDocument() override;
    BoardProject const& project() const { return m_project; }
    QUndoStack* undoStack() { return &m_undo; }
    QString const& path() const { return m_path; }
    BoardPanel const* panel(int shot, int panel) const;

    bool open(QString const& path, QString* error = nullptr);
    bool openPack(QString const& pack, bool keepCache, QString* error = nullptr);
    QString const& packPath() const { return m_pack; }
    bool isPackCommitted() const;
    // Only the exact open native session owns this optional, in-memory export evidence.
    std::shared_ptr<BoardPackedPicture::Proof const> packedPictureProof() const;
    bool commitPack(QString* error = nullptr);
    void close();
    bool save(QString* error = nullptr);
    struct CopyDraft {
        struct PanelEdit {
            int shot;
            int panel;
            std::optional<int> frames;
            QString name;
        };
        BoardView view;
        int shot;
        int panel;
        int layer;
        std::optional<Drawing> artwork;
        QString artworkLabel;
        std::optional<PanelEdit> metadata;
    };
    bool saveAs(QString const& path, QString* error = nullptr, CopyDraft const* draft = nullptr);
    // True means both data files were written; detail can still report a cache-marker warning.
    bool commitPackWithDraft(CopyDraft const& draft, QString* detail);
    enum class PackedCopyResult { Failed, Written, Opened };
    PackedCopyResult saveAsPacked(QString const& path, CopyDraft const& draft, QString* error = nullptr);
    bool hasRecovery() const;
    bool writeRecovery(QString* error = nullptr);
    bool recover(QString* error = nullptr);
    bool isLegacyProject() const { return m_legacy; }
    qsizetype moveUnusedArtwork(QString& recoveryFolder, QString* error = nullptr) const;
    qsizetype moveUnusedAssets(QString& recoveryFolder, QString* error = nullptr) const;
    qsizetype findUnusedAssets(QStringList& files, QString* error = nullptr) const;
    QString extractProject(int first, int last, QString const& name, QString const& directory, QString* error = nullptr) const;
    QString splitProject(int firstSceneOfSecondPart, QString const& name, QString const& directory, QString* error = nullptr) const;
    bool insertProject(BoardProject source, QString const& sourceFile, int after, bool useImportedSound, QString* error = nullptr);
    bool setSceneDetails(int scene, QString const& name, QString const& sequence, QString const& act);
    bool setPanelName(int scene, int panel, QString const& name);
    bool setPanelReviewStatus(int scene, int panel, BoardPanel::ReviewStatus expected, BoardPanel::ReviewStatus status);
    bool setPanelReviewNote(int scene, int panel, QString const& expected, QString const& text, QString* error = nullptr);
    bool setPanelReviewCues(int scene, int panel, QVector<BoardReviewCue> const& expected,
                            QVector<BoardReviewCue> const& cues, QString* error = nullptr);
    bool setUpReviewExchange(QString* error);
    bool applyReviewExchange(BoardReviewExchange::Packet const& packet, BoardReviewExchange::Preview const& reviewed, QString* error);
    bool setSceneNamesLocked(int scene, bool locked);
    bool renameSceneGroup(int scene, BoardProject::SceneGroup group, QString const& name);
    bool setTitles(QString const& title, QString const& subtitle);
    bool setDetails(QString const& episode, QString const& copyright, int startFrame);
    bool setFormat(BoardFormat const& format, QString* error = nullptr);
    // Records where the project is being looked at for the next explicit save; not an edit.
    void setView(BoardView const& view) { m_project.view = view; }
    bool canAddShot(QString const& name, int frames) const;
    bool addShot(QString const& name, int frames, int after = -1);
    bool removeShot(int shot);
    bool canAddPanel(int shot, int frames) const;
    bool addPanel(int shot, int frames, int after = -1);
    bool removePanel(int shot, int panel);
    bool canSetPanelLength(int shot, int panel, int frames) const;
    bool setPanelLength(int shot, int panel, int frames);
    struct CutBoundary {
        int before = 0, after = 0;
        int minimum = 0, maximum = 0;
        QString issue;
    };
    CutBoundary inspectCutAfter(int shot, int left) const;
    bool adjustCutAfter(int shot, int left, int by);
    static constexpr int minTimingPassPanels = 3;
    static constexpr int maxTimingPassPanels = 8;
    static constexpr int maxTimingHold = 1000000;
    struct TimingPass {
        QVector<int> holds;
        qint64 total = 0;
        QString issue;
    };
    TimingPass inspectTimingPass(int shot, int first, int count) const;
    bool applyTimingPass(int shot, int first, QVector<int> const& reviewed, QVector<int> const& proposed);
    bool setDissolve(int shot, int frames);
    bool canSetCameraKey(int shot, int panel, int frame, BoardCameraPose const& pose) const;
    bool setCameraKey(int shot, int panel, int frame, BoardCameraPose const& pose);
    bool removeCameraKey(int shot, int panel, int frame);
    std::optional<BoardCameraMove> captureCameraMove(int shot, int panel, QString& issue) const;
    bool cameraMoveTouchesDissolve(int shot, int panel) const;
    QString cameraMoveBlock(int shot, int panel, BoardCameraMove const& move) const;
    bool applyCameraMove(int shot, int panel, BoardCameraMove const& move);
    bool nextHistoryChangesCameraMove(bool redo) const;
    bool setSound(BoardSound const& sound);
    bool slipSound(BoardSound const& reviewed, QByteArray const& signature, int sourceOffset);
    bool relinkSound(QString const& asset);
    bool addLayer(int shot, int panel, QString const& name, BoardLayer::Kind kind, int before = -1);
    bool removeLayer(int shot, int panel, int layer);
    bool duplicateLayer(int shot, int panel, int layer);
    bool renameLayer(int shot, int panel, int layer, QString const& name);
    bool moveLayer(int shot, int panel, int layer, int to);
    bool setLayerFlags(int shot, int panel, int layer, bool visible, bool locked);
    bool setLayerDrawing(int shot, int panel, int layer, Drawing const& drawing, QString const& label = {});
    bool importPictures(int shot, int panel, QVector<QPair<QString, QImage>> const& images, int framesPerScene = 0);
    bool addLibraryImages(QVector<QPair<QString, QImage>> const& images);
    bool addLayerToLibrary(int shot, int panel, int layer);
    bool placeLibraryItem(int item, int shot, int panel, int before);
    bool renameLibraryItem(int item, QString const& name);
    bool removeLibraryItem(int item);
    bool setCaption(int shot, int panel, QString const& field, QString const& text, quint64 session = 0);
    static constexpr qsizetype captionCsvLimit = 32 * 1024 * 1024;
    int updateCaptionsFromCsv(QByteArray const& bytes, QString* error = nullptr);
    int replaceCaptionText(QString const& find, QString const& replacement, Qt::CaseSensitivity sensitivity, QString* error = nullptr);
    enum class CaptionReplaceMode { Apply, ValidateOnly };
    // ValidateOnly returns the same prospective count/error without changing the document or its history.
    int replaceCaptionText(QString const& find, QString const& replacement, Qt::CaseSensitivity sensitivity,
                           CaptionReplaceMode mode, QString* error);
struct CaptionReplacement {
        int shot, panel;
        QString field, before, after;
        int replacements;
    };
    class CaptionReplacePreview {
    public:
        QVector<CaptionReplacement> const& rows() const { return m_rows; }
        QString const& issue() const { return m_issue; }
    private:
        friend class BoardDocument;
        BoardDocument const* m_owner = nullptr;
        quint64 m_revision = 0;
        QString m_path, m_pack, m_issue;
        QVector<CaptionReplacement> m_rows;
    };
    CaptionReplacePreview previewCaptionReplacements(QString const& find, QString const& replacement,
                                                      Qt::CaseSensitivity sensitivity) const;
    bool captionReplacePreviewCurrent(CaptionReplacePreview const& preview) const;
    bool applyCaptionReplacements(CaptionReplacePreview const& preview, QVector<int> checkedRows, QString* error = nullptr);
    bool nextHistoryChangesCaptionBatch(bool redo) const;
    bool addCaptionField(QString const& field);
    bool removeCaptionField(QString const& field);
    bool canDuplicateShot(int shot) const;
    bool duplicateShot(int shot);
    bool splitShot(int shot, int firstPanel);
    bool canDuplicatePanel(int shot, int panel) const;
    bool duplicatePanel(int shot, int panel);
    static bool canPickUpPanel(BoardPanel const& item);
    static qint64 panelPickupWeight(BoardPanel const& item);
    QString panelArtworkReplacementBlock(int shot, int panel, BoardPanel const& pickup) const;
    bool replacePanelArtwork(int shot, int panel, BoardPanel const& pickup, QString* error = nullptr);
    bool nextHistoryReplacesPanelArtwork(bool redo) const;
    QString panelCopyInsertionBlock(int shot, int anchor, bool after, BoardPanel const& item) const;
    int insertPanelCopy(int shot, int anchor, bool after, BoardPanel const& item, QString* error = nullptr);
    bool splitPanel(int shot, int panel, int firstFrames);
    bool canMoveShot(int source, int target, bool after) const;
    int moveShot(int source, int target, bool after);
    bool canMovePanel(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after) const;
    QPair<int, int> movePanel(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after);

signals:
    void projectAboutToReset();
    void projectChanged();
    // Review-only history steps do not invalidate the Stage, Timeline or library.
    void panelReviewStatusChanged();
    void panelReviewNoteChanged();
    void panelReviewCuesChanged();
    void panelCaptionBatchChanged();

private:
    struct PreparedCopy {
        std::optional<BoardProject> artworkStep;
        QString artworkLabel;
        BoardProject project;
        QString metadataLabel;
    };
    std::optional<PreparedCopy> prepareCopy(CopyDraft const& draft, QString* error) const;
    bool openPackLocked(QString const& canonical, bool keepCache, std::unique_ptr<QLockFile> lock, QString* error);
    bool hasPanel(int shot, int panel) const;
    bool captionReplacementWritable() const;
    bool hasLayer(int shot, int panel, int layer) const;
    static bool writePanelCaption(BoardPanel& panel, QString const& field, QString const& text);
    static void appendLibraryLayer(QVector<BoardLayer>& items, BoardLayer layer);
    bool canEmbedPictures(QVector<QPair<QString, QImage>> const& images) const;
    bool fitsFrames(int frames, int replacing = 0) const;
    bool appendPanelAllowed(int frames) const;
    bool canGrow(qsizetype panels, qint64 frames) const;
    QString writeSceneRange(int first, int last, QString const& name, QString const& directory, QString* error) const;
    QString uniqueShotName(QString const& base) const;
    qsizetype moveUnusedFiles(QString& recoveryFolder, QString* error, bool includeSound, QStringList* preview = nullptr) const;
    QSet<QString> soundAssets(QSet<QString>& missingRelinkSources) const;
    static std::unique_ptr<QLockFile> lockProject(QString const& path, QString* error);
    QString recoveryPath() const;
    void clearRecovery();
    void leavePack();
    std::shared_ptr<BoardPackedPicture::Proof const> beforePackedPictureWrite() const;
    void afterPackedPictureWrite(std::shared_ptr<BoardPackedPicture::Proof const> const& proof, bool packed,
                                 BoardProjectFolder::Published const* published = nullptr);
    void resetProject(BoardProject project, QString path, bool legacy = false);
    void applyPanelArtwork(int shot, int panel, QVector<BoardLayer> layers);
    void renewPanelReviewIdentity(BoardPanel& panel) const;
    void apply(BoardProject project, QString const& label, quint64 session = 0, QString const& missingRelinkSource = {});

    BoardProject m_project;
    QString m_path;
    unsigned m_historyChanges = 0;
    quint64 m_captionReplaceRevision = 0;
    QUndoStack m_undo;
    std::unique_ptr<QLockFile> m_projectLock;
    std::unique_ptr<QLockFile> m_packLock;
    QString m_pack;
    std::shared_ptr<BoardPackedPicture::Proof const> m_packedPicture;
    bool m_legacy = false;
    bool m_wroteRecovery = false;
};
