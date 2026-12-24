// Eclipse - how the controls the stylesheet leaves to the style are drawn: fields, check marks, arrows and frames.
#pragma once

#include <QProxyStyle>

class EclipseStyle : public QProxyStyle {
    Q_OBJECT

public:
    EclipseStyle();

    void drawPrimitive(PrimitiveElement element, QStyleOption const* option, QPainter* painter, QWidget const* widget = nullptr) const override;
    void drawComplexControl(ComplexControl control, QStyleOptionComplex const* option, QPainter* painter, QWidget const* widget = nullptr) const override;
};
