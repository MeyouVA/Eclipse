// Eclipse - the Camera view: the box the Text tool is typed into, its lines one under the other.
#pragma once

#include <QPlainTextEdit>

#include "EclipseExport.h"

class Document;
struct Drawing;

class ECLIPSE_CANVAS_API TextEntry : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit TextEntry(QWidget* parent = nullptr);

    QString text() const;
    void setText(QString const& words);
    // Where the next letter typed goes: so many letters into the words.
    void setCursorPosition(int position);
    // As high as its lines need, at least `least` wide.
    void fit(int least);
    void bindFill(Document const& document, int layer, int sheet, int index, Drawing const& drawing);
    bool wouldProtectFill(Document const& document, int layer, Drawing const& before, Drawing const& after) const;

signals:
    void returnPressed();       // Enter: the words are done

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    struct FillBinding {
        Document const* document = nullptr;
        quint64 drawing = 0;
        quint64 fill = 0;
        int layer = 0;
        int symbol = 0;
        int sheet = 0;
        int index = -1;
    } m_fillBinding;
};
