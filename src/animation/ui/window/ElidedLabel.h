// Eclipse - a label that shows as much of its text as its width allows (cut short with an ellipsis, whole in its tooltip), and never
// asks for more room than a little: the Camera view's strip uses it for messages, so a long one does not widen the view.
#pragma once

#include <QLabel>
#include <QResizeEvent>
#include <QStylePainter>

#include <algorithm>

class ElidedLabel : public QLabel {
public:
    using QLabel::QLabel;
    enum class WidthMode { Message, CompactMessage, Readout };
    void setWidthMode(WidthMode mode, QString const& compactReference = {})
    {
        m_widthMode = mode;
        m_compactReference = compactReference;
        if (mode == WidthMode::Readout)
            QLabel::setText(m_full);
        setAccessibleName(mode == WidthMode::Message ? QString() : m_full);
        updateGeometry();
        refit();
    }
    // Show as much as fits, with optional explanatory help in place of the automatic tooltip.
    void setFullText(QString const& text, QString const& help = {}, QString const& minimumText = {})
    {
        m_full = text;
        m_help = help;
        m_minimumText = minimumText;
        if (m_widthMode == WidthMode::Readout)
            QLabel::setText(m_full);
        if (m_widthMode != WidthMode::Message)
            setAccessibleName(m_full);
        updateGeometry();
        refit();
    }
    QString fullText() const { return m_full; }
    QString paintedText() const { return m_widthMode == WidthMode::Readout ? m_painted : text(); }
    QSize minimumSizeHint() const override
    {
        int const height = QLabel::minimumSizeHint().height();
        if (m_widthMode == WidthMode::Message)
            return QSize(160, height);
        if (m_widthMode == WidthMode::CompactMessage)
            return QSize(std::min(160, fontMetrics().horizontalAdvance(m_compactReference) + textInsets()), height);
        int const natural = fontMetrics().horizontalAdvance(m_full);
        // Keep a useful prefix (such as the frame number) and an ellipsis, not the full readout.
        int const ellipsis = fontMetrics().horizontalAdvance(QChar(0x2026));
        int const prefix = fontMetrics().horizontalAdvance(m_minimumText);
        return QSize(std::min(natural, prefix + (m_minimumText == m_full ? 0 : ellipsis)) + textInsets(), height);
    }
    QSize sizeHint() const override
    {
        int const height = QLabel::sizeHint().height();
        int const textWidth = fontMetrics().horizontalAdvance(m_widthMode == WidthMode::CompactMessage ? m_compactReference : m_full);
        // Readouts keep their native preferred width whenever the row has the room.
        return m_widthMode == WidthMode::Readout ? QLabel::sizeHint() : QSize(std::min(textWidth + 8, 360), height);
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        if (m_widthMode != WidthMode::Readout || m_painted == m_full) {
            QLabel::paintEvent(event);
            return;
        }
        // Keep the label's actual value intact; only the readout's paint is shortened.
        QFrame::paintEvent(event);
        QStylePainter painter(this);
        Qt::Alignment const align = QStyle::visualAlignment(layoutDirection(), alignment());
        QRect area = contentsRect().adjusted(margin(), margin(), -margin(), -margin());
        int const inset = indent() >= 0 ? indent()
                        : frameWidth() > 0 ? std::max(0, fontMetrics().horizontalAdvance(QLatin1Char('x')) / 2 - margin()) : 0;
        if (align & Qt::AlignLeft)
            area.adjust(inset, 0, 0, 0);
        else if (align & Qt::AlignRight)
            area.adjust(0, 0, -inset, 0);
        painter.drawItemText(area, int(align) | int(Qt::TextSingleLine), palette(), isEnabled(), m_painted, foregroundRole());
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        refit();
    }

private:
    int textInsets() const
    {
        int const padding = width() - contentsRect().width() + 2 * margin();
        if (m_widthMode != WidthMode::Readout)
            return padding + 4;
        // Match a plain QLabel's preferred width, including its automatic indent on a styled frame.
        int const labelIndent = indent() >= 0 ? indent()
                              : frameWidth() > 0 ? std::max(0, fontMetrics().horizontalAdvance(QLatin1Char('x')) - 2 * margin()) : 0;
        return padding + labelIndent;
    }
    void refit()
    {
        int const room = m_widthMode == WidthMode::CompactMessage ? contentsRect().width() - 2 * margin()
            : width() - (m_widthMode == WidthMode::Message ? 4 : textInsets());
        QString const shown = fontMetrics().elidedText(m_full, Qt::ElideRight, std::max(0, room));
        if (m_widthMode == WidthMode::Readout) {
            if (m_painted != shown) {
                m_painted = shown;
                update();
            }
        } else if (text() != shown) {
            QLabel::setText(shown);
        }
        setToolTip(m_help.isEmpty() ? (shown == m_full ? QString() : m_full) : m_help);
    }
    QString m_full;
    QString m_help;
    QString m_minimumText;
    QString m_painted;
    WidthMode m_widthMode = WidthMode::Message;
    QString m_compactReference;
};
