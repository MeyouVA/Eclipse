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
        connect(&canvas, &Canvas::drawingInputRejected, this, [this](QString const& reason) { showReason(reason); });
        connect(&canvas, &Canvas::currentCellChanged, this, [this] {
            if (!m_playbackReason)
                dismiss();
        });
        connect(&canvas, &Canvas::toolChanged, this, &DrawingInputNotice::dismiss);
        connect(&canvas, &Canvas::drawingViewChanged, this, &DrawingInputNotice::dismiss);
        connect(canvas.document(), &Document::changed, this, &DrawingInputNotice::dismiss);
        canvas.installEventFilter(this);
    }

    void showPlaybackReason(QString const& reason) { showReason(reason, true); }
    void clearPlaybackReason()
    {
        if (m_playbackReason)
            dismiss();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == &m_canvas) {
            if (event->type() == QEvent::Hide) {
                dismiss();
            } else if (event->type() == QEvent::Resize && m_timer.isActive()) {
                QSize const room = availableRoom();
                if (room.isEmpty())
                    dismiss();
                else
                    placeNotice(room);  // Geometry alone does not renew or re-announce the reason.
            }
        }
        return QLabel::eventFilter(watched, event);
    }

private:
    static constexpr int kInset = 8;

    QSize availableRoom() const
    {
        return m_canvas.size() - QSize(kInset * 2, kInset * 2);
    }

    void placeNotice(QSize const& room)
    {
        int const width = std::min(room.width(), sizeHint().width());
        int const height = std::max(minimumSizeHint().height(), heightForWidth(width));
        resize(width, std::min(room.height(), height));
        move(layoutDirection() == Qt::RightToLeft ? m_canvas.width() - width - kInset : kInset, kInset);
    }

    void showReason(QString const& reason, bool playback = false)
    {
        QSize const room = availableRoom();
        if (!m_canvas.isVisible() || room.isEmpty())
            return;
        bool const announce = isHidden() || text() != reason;
        m_playbackReason = playback;
        setText(reason);
        setAccessibleName(reason);
        placeNotice(room);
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
        m_playbackReason = false;
        if (isHidden())
            return;
        m_timer.stop();
        hide();
        clear();
        setAccessibleName({});
    }

    Canvas& m_canvas;
    QTimer m_timer;
    bool m_playbackReason = false;
};
