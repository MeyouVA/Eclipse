#pragma once

#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QAccessible>
#include <QEvent>
#include <QLabel>
#include <QTimer>

#include <algorithm>

// Local feedback for the Animation Camera and Drawing views. It is not part of
// their layout or painted drawing and never participates in pointer input.
class DrawingInputNotice final : public QLabel {
public:
    explicit DrawingInputNotice(Canvas& canvas) : QLabel(&canvas), m_canvas(canvas)
    {
        setObjectName(QStringLiteral("DrawingInputNotice"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        setTextFormat(Qt::PlainText);
        setWordWrap(true);
        setMargin(7);
        setIndent(0);
        setAttribute(Qt::WA_StyledBackground);
        hide();

        m_timer.setSingleShot(true);
        m_timer.setInterval(3400);
        connect(&m_timer, &QTimer::timeout, this, &DrawingInputNotice::dismiss);
        connect(&canvas, &Canvas::drawingInputRejected, this, &DrawingInputNotice::showReason);
        connect(&canvas, &Canvas::currentCellChanged, this, &DrawingInputNotice::dismiss);
        connect(&canvas, &Canvas::toolChanged, this, &DrawingInputNotice::dismiss);
        connect(&canvas, &Canvas::drawingViewChanged, this, &DrawingInputNotice::dismiss);
        connect(canvas.document(), &Document::changed, this, &DrawingInputNotice::dismiss);
        canvas.installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == &m_canvas && (event->type() == QEvent::Hide || event->type() == QEvent::Resize))
            dismiss();
        return QLabel::eventFilter(watched, event);
    }

private:
    void showReason(QString const& reason)
    {
        constexpr int inset = 8;
        QSize const room = m_canvas.size() - QSize(inset * 2, inset * 2);
        if (!m_canvas.isVisible() || room.isEmpty())
            return;
        bool const announce = isHidden() || text() != reason;
        setText(reason);
        setAccessibleName(reason);
        int const width = std::min(room.width(), sizeHint().width());
        int const height = std::max(minimumSizeHint().height(), heightForWidth(width));
        resize(width, std::min(room.height(), height));
        move(layoutDirection() == Qt::RightToLeft ? m_canvas.width() - width - inset : inset, inset);
        show();
        raise();
        m_timer.start();
        if (announce) {
            QAccessibleEvent alert(this, QAccessible::Alert);
            QAccessible::updateAccessibility(&alert);
        }
    }

    void dismiss()
    {
        if (isHidden())
            return;
        m_timer.stop();
        hide();
        clear();
        setAccessibleName({});
    }

    Canvas& m_canvas;
    QTimer m_timer;
};
