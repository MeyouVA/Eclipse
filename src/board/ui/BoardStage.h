#pragma once

#include "board/model/BoardCamera.h"
#include "board/model/BoardProject.h"

#include <QWidget>
#include <QPair>
#include <optional>

class BoardDocument;
class BoardCameraCanvas;
class BoardPreview;
class QAction;
class QLabel;
class ElidedLabel;
class QToolBar;
struct BoardProject;
class Document;
class Scene;
class QStackedLayout;

Scene boardPanelScene(BoardProject const& project, int shot, int panel, BoardCameraPose const& camera = {});

class BoardStage : public QWidget {
    Q_OBJECT
public:
    explicit BoardStage(BoardDocument* document, QWidget* parent = nullptr);
    void showPanel(int shot, int panel, int layer, bool fit);
    bool commitTextForPanel(int shot, int panel);
    int textLayerForPanel(int shot, int panel) const;
    void chooseLayer(int layer);
    int activeLayer() const { return m_layer; }
    void chooseTool(QString const& tool);
    void fit();
    void zoom(bool in);
    void setToolLabel(QString const& text);
    QWidget* createToolProperties(QWidget* parent);
    void setViewActions(QList<QAction*> const& actions);
    void setViewMenuActions(QList<QAction*> const& editActions, QList<QAction*> const& otherActions);
    // Display-only view changes: they never touch the artwork, the camera or exports.
    bool viewCommand(QString const& command);
    void setMirrored(bool mirrored);
    bool mirrored() const;
    BoardView view() const;
    void applyView(BoardView const& view);
    void focusCanvas(bool resumeText);
    BoardCameraCanvas* canvas() const { return m_canvas; }
    enum class PreviewReason { Dissolve, Camera, Playback, PlaybackWithCamera };
    void showPreview(QPair<int, int> panel, int frame, int projectFrame, QPair<int, int> previous, double mix,
        PreviewReason reason);
    void hidePreview();
    void setCameraFrame(int frame, int projectFrame = -1);
    void showCameraGuide(bool show);
    bool cameraTool() const;
    bool writingArtwork() const { return m_writing; }

signals:
    void message(QString const& text);
    void viewChanged();
    void editViewAvailableChanged(bool available);

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void captureArtwork();
    bool editingViewShown() const;
    void updateViewLabels();
    void updateViewHelp(QString const& help);
    void updateFooterHelp();
    void updateEditPosition();
    BoardDocument* m_board;
    Document* m_scratch;
    BoardCameraCanvas* m_canvas;
    BoardPreview* m_preview;
    QStackedLayout* m_stack;
    QToolBar* m_viewBar;
    QLabel* m_zoomLabel;
    ElidedLabel* m_viewLabel;
    QLabel* m_title;
    class QToolButton* m_viewMenu;
    ElidedLabel* m_layerLabel;
    ElidedLabel* m_toolLabel;
    ElidedLabel* m_editPosition;
    ElidedLabel* m_previewPosition;
    PreviewReason m_previewReason = PreviewReason::Dissolve;
    int m_layer = -1;
    int m_frame = 0;
    int m_projectFrame = -1;
    QPair<int, int> m_panel{-1, -1};
    struct TextSource {
        QPair<int, int> panel;
        int layer;
        quint64 scene;
    };
    std::optional<TextSource> m_textSource;
    quint64 m_scratchScene = 0;
    bool m_loading = false;
    bool m_writing = false;
};
