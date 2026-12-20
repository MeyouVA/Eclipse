// Eclipse - a label that shows as much of its text as its width allows (cut short with an ellipsis, whole in its tooltip), and never
// asks for more room than a little: the Camera view's strip uses it for messages, so a long one does not widen the view.
#pragma once

#include <QFontMetricsF>
#include <QLabel>
#include <QResizeEvent>
#include <QStylePainter>
#include <QtMath>

#include <algorithm>

class ElidedLabel : public QLabel {
public:
    using QLabel::QLabel;
    enum class WidthMode { Message, CompactMessage, Readout, FrameReadout };
    void setWidthMode(WidthMode mode, QString const& compactReference = {})
    {
        m_widthMode = mode;
        m_compactReference = compactReference;
        if (isReadout())
            QLabel::setText(m_full);
        setAccessibleName(mode == WidthMode::Message ? QString() : m_full);
        updateGeometry();
        refit();
    }
    // A readout may provide separate native sizing text so extra detail never widens its pane.
    void setFullText(QString const& text, QString const& help = {}, QString const& minimumText = {},
                     QString const& layoutText = {})
    {
        m_full = text;
        m_help = help;
        m_minimumText = minimumText;
        if (isReadout())
            QLabel::setText(layoutText.isNull() ? m_full : layoutText);
        if (m_widthMode != WidthMode::Message)
            setAccessibleName(m_full);
        updateGeometry();
        refit();
    }
    void setFrameReadout(QString const& text, QString const& prefix, int number, int frameCount)
    {
        m_frameNumber = QString::number(number);
        m_frameDigits = 1;
        // Budget only the six compact digits supported by Scene Length, not an arbitrary loaded index.
        for (int n = frameCount; n >= 10 && m_frameDigits < 6; n /= 10)
            ++m_frameDigits;
        setFullText(text, QString(), prefix);
    }
    QString fullText() const { return m_full; }
    QString paintedText() const { return isReadout() ? m_painted : text(); }
    QSize minimumSizeHint() const override
    {
        int const height = QLabel::minimumSizeHint().height();
        if (m_widthMode == WidthMode::Message)
            return QSize(160, height);
        if (m_widthMode == WidthMode::CompactMessage)
            return QSize(std::min(160, fontMetrics().horizontalAdvance(m_compactReference) + textInsets()), height);
        if (m_widthMode == WidthMode::FrameReadout) {
            QFontMetricsF const metrics(font());
            qreal widestDigit = 0;
            for (char digit = '0'; digit <= '9'; ++digit)
                widestDigit = std::max(widestDigit, metrics.horizontalAdvance(QLatin1Char(digit)));
            int const bare = qCeil(widestDigit * m_frameDigits);
            int const shortLabel = qCeil(metrics.horizontalAdvance(m_compactReference));
            return QSize(std::max(bare, shortLabel) + textInsets(), height);
        }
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
        return isReadout() ? QLabel::sizeHint() : QSize(std::min(textWidth + 8, 360), height);
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        if (!isReadout() || (m_painted == m_full && QLabel::text() == m_full)) {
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
    bool isReadout() const { return m_widthMode == WidthMode::Readout || m_widthMode == WidthMode::FrameReadout; }
    int textInsets() const
    {
        int const padding = width() - contentsRect().width() + 2 * margin();
        if (!isReadout())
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
        QFontMetrics const metrics = fontMetrics();
        QString shown = metrics.elidedText(m_full, Qt::ElideRight, std::max(0, room));
        if (m_widthMode == WidthMode::FrameReadout && shown != m_full && !m_minimumText.isEmpty()) {
            bool const hasPrefix = shown.startsWith(m_minimumText)
                && (shown.size() == m_minimumText.size() || shown.at(m_minimumText.size()).isSpace());
            if (!hasPrefix) {
                if (metrics.horizontalAdvance(m_minimumText) <= room)
                    shown = m_minimumText;
                else if (metrics.horizontalAdvance(m_frameNumber) <= room)
                    shown = m_frameNumber;
                else {
                    QString const marker(QChar(0x2026));
                    shown = metrics.horizontalAdvance(marker) <= room ? marker : QString();
                }
            }
        }
        if (isReadout()) {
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
    QString m_frameNumber;
    int m_frameDigits = 1;
};
