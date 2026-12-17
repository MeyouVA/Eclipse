// Eclipse - number boxes that can be dragged.
#include "canvas/NumberScrub.h"

#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <cmath>

NumberScrub::NumberScrub(QAbstractSpinBox* box, QLineEdit* field, Timing timing, Around around)
    : QObject(box), m_around(std::move(around)), m_box(box), m_field(field), m_timing(timing)
{
}

void NumberScrub::attach(QAbstractSpinBox* box, Timing timing, Around around)
{
    QLineEdit* const field = box ? box->findChild<QLineEdit*>() : nullptr;
    if (!field || (!qobject_cast<QSpinBox*>(box) && !qobject_cast<QDoubleSpinBox*>(box)))
        return;
    field->installEventFilter(new NumberScrub(box, field, timing, std::move(around)));
    field->setCursor(Qt::SizeHorCursor);
}

double NumberScrub::value() const
{
    if (auto* box = qobject_cast<QSpinBox*>(m_box))
        return box->value();
    return static_cast<QDoubleSpinBox*>(m_box)->value();
}

void NumberScrub::setValue(double next)
{
    if (auto* box = qobject_cast<QSpinBox*>(m_box))
        box->setValue(qRound(std::clamp(next, double(box->minimum()), double(box->maximum()))));
    else
        static_cast<QDoubleSpinBox*>(m_box)->setValue(next);
}

bool NumberScrub::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_field)
        return false;
    if (!m_box->isEnabled() || m_box->isReadOnly() || event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse) {
        if (m_scrubbing && m_timing == OnRelease) {
            QSignalBlocker const quiet(m_box);
            setValue(m_start);
        }
        m_down = m_scrubbing = false;
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton)
            return false;
        m_down = true;
        m_scrubbing = false;
        ++m_drag;
        m_press = mouse->globalPosition().toPoint();
        m_start = value();
        return false;   // a click without a drag still puts the cursor in the text
    }
    case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!m_down || !(mouse->buttons() & Qt::LeftButton))
            return false;
        int const across = mouse->globalPosition().toPoint().x() - m_press.x();
        if (!m_scrubbing && std::abs(across) < 4)
            return false;
        if (!m_scrubbing) {
            m_scrubbing = true;
            m_field->deselect();
        }
        double const factor = mouse->modifiers() & Qt::ShiftModifier ? 10.0 : mouse->modifiers() & Qt::AltModifier ? 0.1 : 1.0;
        auto* const integer = qobject_cast<QSpinBox*>(m_box);
        double const step = integer ? integer->singleStep() : static_cast<QDoubleSpinBox*>(m_box)->singleStep();
        double const next = m_start + across * step * factor;
        if (m_timing == OnRelease) {
            QSignalBlocker const quiet(m_box);
            setValue(next);
        } else if (m_around)
            m_around(m_drag, [this, next] { setValue(next); });
        else
            setValue(next);
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton)
            return false;
        bool const was = m_scrubbing;
        m_down = m_scrubbing = false;
        if (was) {
            if (m_timing == OnRelease) {
                double const finalValue = value();
                {
                    QSignalBlocker const quiet(m_box);
                    setValue(m_start);
                }
                setValue(finalValue);
            }
            m_field->deselect();
            m_field->clearFocus();
        }
        return was;
    }
    default:
        return false;
    }
}
