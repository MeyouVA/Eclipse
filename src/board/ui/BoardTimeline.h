#pragma once

#include "board/model/BoardContent.h"

#include <QAbstractScrollArea>
#include <QPointer>
#include <optional>

struct BoardProject;
class QFontMetrics;
class QToolButton;
class QWheelEvent;

class BoardTimeline : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit BoardTimeline(QWidget* parent = nullptr);
    void setProject(BoardProject const& project);
    void setOverviewRail(bool compact);
    void addSoundtrackSlipControl();
    void addPanelReviewControl();
    void setFrame(int frame, bool follow);
    void revealCurrentFrame();  // Scroll without seeking or changing the current frame.
    bool canRevealSoundtrackStart() const;
    void revealSoundtrackStart();
    bool canRevealSoundtrackEnd() const;
    void revealSoundtrackEnd();
    void zoom(int direction);
    int length() const { return m_length; }
    int frame() const { return m_frame; }
    BoardSpan const* spanAt(int frame) const;
    int panelStart(int shot, int panel) const;

signals:
    void seek(int frame);
    void durationChanged(int shot, int panel, int frames);
    void soundtrackSlipRequested();
    void soundtrackWavMenuRequested(QWidget* source);
    void panelReviewRequested(QWidget* source);
    void illustratedReviewMenuRequested(QWidget* source);

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    QString frameLabel(int frame) const;
    void updateFrameDescription();
    qint64 resizePreviewEnd() const;
    void hideResizePreview();
    QPair<QRect, QString> resizePreviewBadge(QFontMetrics const& metrics, QRect const& area, int gutter) const;
    int rulerGutter() const;
    double xAt(qint64 frame, int gutter) const;
    int frameAt(double x, int gutter) const;
    int scrubFrameAt(QPointF pos, int gutter) const;
    int visibleFrames() const;
    void updateScrollBar();
    void clearPixelWheel();
    bool panPixelWheel(QWheelEvent* event);
    qint64 soundClipEnd() const;  // Exclusive storyboard-frame bound.
    std::optional<QRectF> soundClipRect(int gutter) const;
    QRect soundClipHitRect(int gutter) const;
    QString soundClipToolTip() const;
    void hideTrackToolTip();
    void updateSoundtrackSlipControl(bool exposed = true);
    void updatePanelReviewControl(bool exposed = true);
    std::optional<int> cameraKeyAt(QPointF pos, int gutter) const;
    BoardSpan const* resizeEdgeAt(QPointF pos, int gutter) const;
    void updateResizeCursor(QPointF pos);
    QVector<BoardSpan> m_spans;
    QStringList m_panelLabels;
    QVector<int> m_dissolves;
    QVector<int> m_cameraKeys;
    BoardSound m_sound;
    QPointer<QToolButton> m_soundSlip;
    QPointer<QToolButton> m_panelReview;
    bool m_soundLabelBesideSlip = false;
    bool m_soundContextPressed = false;
    int m_frame = 0;
    int m_length = 0;
    int m_startFrame = 0;
    double m_scale = 5.0;
    double m_pixelWheelRemainder = 0.0;
    bool m_pixelWheelGesture = false;
    int m_resizeStart = 0;
    int m_resizeLength = 0;
    std::optional<qreal> m_resizePressX;
    bool m_resizePreview = false;
    QPair<int, int> m_resizing{-1, -1};
    QString m_trackToolTip;
    QPointF m_resizeHover{-1, -1};
};
