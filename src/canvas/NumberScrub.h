// Eclipse - drag a number box horizontally to change its value (Shift: faster, Alt: finer).
#pragma once

#include "EclipseExport.h"

#include <QObject>
#include <QPoint>

#include <functional>

class QAbstractSpinBox;
class QLineEdit;

class ECLIPSE_CANVAS_API NumberScrub : public QObject {
public:
    // Relative commands such as "move by" must be applied only once per drag.
    enum Timing { Live, OnRelease };
    using Around = std::function<void(quint64 drag, std::function<void()> const&)>;
    static void attach(QAbstractSpinBox* box, Timing timing = Live, Around around = {});

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    NumberScrub(QAbstractSpinBox* box, QLineEdit* field, Timing timing, Around around);
    double value() const;
    void setValue(double value);
    Around m_around;
    QAbstractSpinBox* m_box;
    QLineEdit* m_field;
    Timing m_timing;
    QPoint m_press;
    double m_start = 0.0;
    quint64 m_drag = 0;
    bool m_down = false;
    bool m_scrubbing = false;
};
