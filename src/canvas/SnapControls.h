// Eclipse - the snapping controls of a view's toolbar: move snapping on or off and its grid size, turn snapping and its step.
#pragma once

#include "EclipseExport.h"

#include <QPointer>
#include <QWidget>

class Canvas;
class QToolButton;

class ECLIPSE_CANVAS_API SnapControls : public QWidget {
    Q_OBJECT

public:
    explicit SnapControls(Canvas* canvas, QWidget* parent = nullptr);
    void setButtonIconSize(QSize size);
    void keepCanvasTextFocusOnClick();
    static QList<double> moveSteps();
    static QList<double> angleSteps();

private:
    void refreshState();
    QToolButton* toggle(QString const& name, QString const& icon, QString const& tip);
    QToolButton* chooser(QString const& name, QString const& tip);
    QPointer<Canvas> m_canvas;
    QToolButton* m_move = nullptr;
    QToolButton* m_moveStep = nullptr;
    QToolButton* m_angle = nullptr;
    QToolButton* m_angleStep = nullptr;
};
