#pragma once

#include "board/model/BoardCamera.h"
#include "canvas/Canvas.h"

#include <QPointer>

class QAction;

Pose boardCameraLayerPose(BoardCameraPose const& pose);

class BoardCameraCanvas : public Canvas {
    Q_OBJECT
public:
    explicit BoardCameraCanvas(Document* document, QWidget* parent);
    void setProjectSaveAction(QAction* action);
    bool textEntryComposing() const;
    bool hasTextEntryDraft() const;
    void setCameraTool(bool on);
    void setCameraGuide(bool on);
    void setCameraFrame(QSize size, BoardCameraPose const& pose, bool hasKeys, int frame);
    bool cameraTool() const { return m_cameraTool; }
    QColor strokeInkColour() const { return m_strokeInkColour; }
    void setStrokeInkColour(QColor const& colour)
    {
        if (m_strokeInkColour == colour)
            return;
        m_strokeInkColour = colour;
        emit strokeInkColourChanged();
    }

signals:
    void cameraEdited(BoardCameraPose const& pose);
    void strokeInkColourChanged();

protected:
    QColor unlinkedStrokeColour() const override { return m_strokeInkColour; }
    bool eventFilter(QObject* object, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void tabletEvent(QTabletEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    enum class Drag { None, Pan, Zoom, Rotate };
    QPolygonF framePolygon() const;
    QPointF rotationHandle(QPolygonF const& frame) const;
    void cancelDrag();
    QPointer<QAction> m_projectSaveAction;
    QColor m_strokeInkColour = Qt::black;
    BoardCameraPose m_pose;
    BoardCameraPose m_startPose;
    QSize m_frameSize;
    QPointF m_startMouse;
    int m_frame = 0;
    Drag m_drag = Drag::None;
    bool m_cameraTool = false;
    bool m_cameraGuide = true;
    bool m_hasKeys = false;
};
