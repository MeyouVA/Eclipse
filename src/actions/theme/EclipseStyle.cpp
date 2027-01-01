#include "actions/theme/EclipseStyle.h"

#include <QGroupBox>
#include <QGuiApplication>
#include <QPainter>
#include <QStyleOption>
#include <QToolButton>

#include <algorithm>

namespace {

enum class Point { Up, Down, Left, Right };

// An open arrow, in the middle of the space it has.
void chevron(QPainter& p, QRectF const& space, Point point, QColor const& ink, double most = 4.0)
{
    double const reach = std::clamp(std::min(space.width(), space.height()) * 0.28, 2.0, most);
    QPointF const c = space.center();
    QPolygonF line;
    switch (point) {
    case Point::Up: line = {c + QPointF(-reach, reach / 2), c + QPointF(0, -reach / 2), c + QPointF(reach, reach / 2)}; break;
    case Point::Down: line = {c + QPointF(-reach, -reach / 2), c + QPointF(0, reach / 2), c + QPointF(reach, -reach / 2)}; break;
    case Point::Left: line = {c + QPointF(reach / 2, -reach), c + QPointF(-reach / 2, 0), c + QPointF(reach / 2, reach)}; break;
    case Point::Right: line = {c + QPointF(-reach / 2, -reach), c + QPointF(reach / 2, 0), c + QPointF(-reach / 2, reach)}; break;
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(line);
    p.restore();
}

QColor inkOf(QStyleOption const* option, QPalette::ColorRole role = QPalette::WindowText)
{
    return option->palette.color(option->state & QStyle::State_Enabled ? QPalette::Active : QPalette::Disabled, role);
}

void checkMark(QPainter& p, QStyleOption const* option, bool round)
{
    bool const enabled = option->state & QStyle::State_Enabled;
    bool const on = option->state & QStyle::State_On;
    bool const partly = option->state & QStyle::State_NoChange;
    int const side = std::min(option->rect.width(), option->rect.height());
    QRectF box(0, 0, side - 1, side - 1);
    box.moveCenter(QRectF(option->rect).center());
    QPalette const& colours = option->palette;
    // (A selected row lends its item a highlight of its own, which would hide the box.)
    QPalette const usual = QGuiApplication::palette();
    QColor const accent = usual.color(QPalette::Active, QPalette::Highlight);
    QColor fill = colours.color(QPalette::Active, QPalette::Base), edge = colours.color(QPalette::Active, QPalette::Mid);
    if (on || partly)
        fill = edge = accent;
    else if (enabled && option->state & QStyle::State_MouseOver)
        edge = accent;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (!enabled)
        p.setOpacity(p.opacity() * 0.45);
    p.setPen(QPen(edge, 1.0));
    p.setBrush(fill);
    round ? p.drawEllipse(box) : p.drawRoundedRect(box, 1.5, 1.5);
    QColor const mark = usual.color(QPalette::Active, QPalette::HighlightedText);
    QPointF const c = box.center();
    if (round && on) {
        p.setPen(Qt::NoPen);
        p.setBrush(mark);
        p.drawEllipse(c, side * 0.2, side * 0.2);
    } else if (partly || on) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(mark, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (partly)
            p.drawLine(c - QPointF(side * 0.22, 0), c + QPointF(side * 0.22, 0));
        else
            p.drawPolyline(QPolygonF({c + QPointF(-side * 0.24, 0), c + QPointF(-side * 0.06, side * 0.18), c + QPointF(side * 0.25, -side * 0.18)}));
    }
    p.restore();
}

}  // namespace

EclipseStyle::EclipseStyle()
    : QProxyStyle(QStringLiteral("Fusion"))
{
}

void EclipseStyle::drawPrimitive(PrimitiveElement element, QStyleOption const* option, QPainter* painter, QWidget const* widget) const
{
    switch (element) {
    case PE_IndicatorArrowUp: chevron(*painter, option->rect, Point::Up, inkOf(option)); return;
    // The mark of a button with a menu shares its corner with the icon.
    case PE_IndicatorArrowDown: chevron(*painter, option->rect, Point::Down, inkOf(option), qobject_cast<QToolButton const*>(widget) ? 2.6 : 4.0); return;
    case PE_IndicatorArrowLeft: chevron(*painter, option->rect, Point::Left, inkOf(option)); return;
    case PE_IndicatorArrowRight: chevron(*painter, option->rect, Point::Right, inkOf(option)); return;
    case PE_IndicatorCheckBox:
    case PE_IndicatorItemViewItemCheck: checkMark(*painter, option, false); return;
    case PE_IndicatorRadioButton: checkMark(*painter, option, true); return;
    case PE_FrameGroupBox: {
        if (widget && widget->property("card").toBool()) {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setBrush(Qt::NoBrush);
            painter->setPen(option->palette.color(QPalette::Active, QPalette::Mid));
            painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
            painter->restore();
            return;
        }
        // A rule under the heading holds a group together; no box round it, and none without a heading.
        if (auto const* const group = qobject_cast<QGroupBox const*>(widget); group && group->isFlat() && group->title().isEmpty())
            return;
        painter->fillRect(QRect(option->rect.left(), option->rect.top(), option->rect.width(), 1), option->palette.color(QPalette::Active, QPalette::Mid));
        return;
    }
    default: QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
}

void EclipseStyle::drawComplexControl(ComplexControl control, QStyleOptionComplex const* option, QPainter* painter, QWidget const* widget) const
{
    if (auto const* combo = qstyleoption_cast<QStyleOptionComboBox const*>(option); control == CC_ComboBox && combo) {
        if (option->subControls & SC_ComboBoxFrame && combo->frame) {
            QStyleOptionComboBox plain(*combo);
            plain.subControls &= ~SC_ComboBoxArrow;
            QProxyStyle::drawComplexControl(control, &plain, painter, widget);
        }
        if (option->subControls & SC_ComboBoxArrow)
            chevron(*painter, proxy()->subControlRect(control, option, SC_ComboBoxArrow, widget), Point::Down, inkOf(option, QPalette::ButtonText));
        return;
    }
    auto const* spin = qstyleoption_cast<QStyleOptionSpinBox const*>(option);
    if (control != CC_SpinBox || !spin) {
        QProxyStyle::drawComplexControl(control, option, painter, widget);
        return;
    }
    bool const enabled = option->state & State_Enabled;
    QPalette const& colours = option->palette;
    QRectF const box = QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (spin->frame && option->subControls & SC_SpinBoxFrame) {
        painter->setPen(colours.color(QPalette::Active, enabled && option->state & State_HasFocus ? QPalette::Highlight : QPalette::Mid));
        painter->setBrush(colours.color(QPalette::Active, QPalette::Base));
        painter->drawRoundedRect(box, 2, 2);
    }
    if (spin->buttonSymbols != QAbstractSpinBox::NoButtons) {
        auto button = [&](SubControl which, Point point, QAbstractSpinBox::StepEnabledFlag step) {
            if (!(option->subControls & which))
                return;
            QRectF const space = proxy()->subControlRect(CC_SpinBox, option, which, widget);
            bool const works = enabled && spin->stepEnabled & step;
            if (works && option->activeSubControls == which && option->state & (State_MouseOver | State_Sunken)) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(colours.color(QPalette::Active, option->state & State_Sunken ? QPalette::Highlight : QPalette::Button));
                painter->drawRoundedRect(space.adjusted(1, 1, -1, -1), 2, 2);
            }
            QColor const ink = colours.color(works ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText);
            if (spin->buttonSymbols == QAbstractSpinBox::PlusMinus) {
                QPointF const c = space.center();
                painter->setPen(QPen(ink, 1.3));
                painter->drawLine(c - QPointF(2.5, 0), c + QPointF(2.5, 0));
                if (point == Point::Up)
                    painter->drawLine(c - QPointF(0, 2.5), c + QPointF(0, 2.5));
            } else {
                chevron(*painter, space, point, ink);
            }
        };
        button(SC_SpinBoxUp, Point::Up, QAbstractSpinBox::StepUpEnabled);
        button(SC_SpinBoxDown, Point::Down, QAbstractSpinBox::StepDownEnabled);
    }
    painter->restore();
}
