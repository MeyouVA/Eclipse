// Eclipse - a number box that can be dragged: press on it and pull left or right to change the value (Shift: faster, Alt: finer).
#pragma once

#include <QObject>
#include <QPoint>

#include <functional>

class QDoubleSpinBox;
class QLineEdit;

class NumberScrub : public QObject {
public:
    // `around` runs each change of the drag (to make the drag one step of undo).
    using Around = std::function<void(std::function<void()> const&)>;
    static void attach(QDoubleSpinBox* box, Around around = {});

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    NumberScrub(QDoubleSpinBox* box, QLineEdit* field, Around around);
    Around m_around;
    QDoubleSpinBox* m_box;
    QLineEdit* m_field;
    QPoint m_press;
    double m_start = 0.0;
    bool m_down = false;
    bool m_scrubbing = false;
};
