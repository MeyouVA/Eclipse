// Eclipse - number boxes that can be dragged.
#include "animation/ui/panels/NumberScrub.h"

#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QMouseEvent>

#include <cmath>

NumberScrub::NumberScrub(QDoubleSpinBox* box, QLineEdit* field, Around around)
    : QObject(box), m_around(std::move(around)), m_box(box), m_field(field)
{
}

void NumberScrub::attach(QDoubleSpinBox* box, Around around)
{
    QLineEdit* const field = box ? box->findChild<QLineEdit*>() : nullptr;
    if (!field)
        return;
    field->installEventFilter(new NumberScrub(box, field, std::move(around)));
    field->setCursor(Qt::SizeHorCursor);
}

bool NumberScrub::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_field || !m_box->isEnabled() || m_box->isReadOnly())
        return false;
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton)
            return false;
        m_down = true;
        m_scrubbing = false;
        m_press = mouse->globalPosition().toPoint();
        m_start = m_box->value();
        return false;   // a click without a drag still puts the cursor in the text
    }
    case QEvent::MouseMove: {
        if (!m_down)
            return false;
        auto* mouse = static_cast<QMouseEvent*>(event);
        int const across = mouse->globalPosition().toPoint().x() - m_press.x();
        if (!m_scrubbing && std::abs(across) < 4)
            return false;
        if (!m_scrubbing) {
            m_scrubbing = true;
            m_field->deselect();
        }
        double const factor = mouse->modifiers() & Qt::ShiftModifier ? 10.0 : mouse->modifiers() & Qt::AltModifier ? 0.1 : 1.0;
        double const value = m_start + across * m_box->singleStep() * factor;
        if (m_around)
            m_around([this, value] { m_box->setValue(value); });
        else
            m_box->setValue(value);
        return true;
    }
    case QEvent::MouseButtonRelease: {
        bool const was = m_scrubbing;
        m_down = m_scrubbing = false;
        if (was) {
            m_field->deselect();
            m_field->clearFocus();
        }
        return was;
    }
    default:
        return false;
    }
}
