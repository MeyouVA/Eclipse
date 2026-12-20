// Eclipse - the Camera view: the box the Text tool is typed into.
#include "canvas/TextEntry.h"
#include "model/document/Commands.h"

#include <algorithm>

#include <QKeyEvent>
#include <QTextCursor>

TextEntry::TextEntry(QWidget* parent)
    : QPlainTextEdit(parent)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabChangesFocus(true);
    document()->setDocumentMargin(2.0);
}

QString TextEntry::text() const
{
    // Keep the authored whitespace. Qt's plain-text conversion also changes no-break spaces.
    QString words = document()->toRawText();
    words.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    words.replace(QChar::LineSeparator, QLatin1Char('\n'));
    return words;
}

void TextEntry::setText(QString const& words)
{
    setPlainText(words);
    moveCursor(QTextCursor::End);
}

void TextEntry::setCursorPosition(int position)
{
    QTextCursor cursor = textCursor();
    cursor.setPosition(std::clamp(position, 0, int(text().size())));
    setTextCursor(cursor);
}

void TextEntry::fit(int least)
{
    QFontMetrics const metrics(font());
    int const lines = std::max(1, int(document()->blockCount()));
    int widest = 0;
    for (QString const& line : text().split(QLatin1Char('\n')))
        widest = std::max(widest, metrics.horizontalAdvance(line));
    resize(std::max(least, widest + metrics.averageCharWidth() * 3 + 8), lines * metrics.lineSpacing() + 6);
}

void TextEntry::bindFill(Document const& document, int layer, int sheet, int index, Drawing const& drawing)
{
    auto const& fills = drawing.fillsOf(sheet);
    if (!drawing.editIdentity || index < 0 || index >= fills.size() || !fills[index].sourceIdentity)
        return;
    m_fillBinding = {&document, drawing.editIdentity, fills[index].sourceIdentity,
                     layer, document.currentSymbolId(), sheet, index};
}

bool TextEntry::wouldProtectFill(Document const& document, int layer, Drawing const& before, Drawing const& after) const
{
    auto const& binding = m_fillBinding;
    if (binding.document != &document || binding.symbol != document.currentSymbolId() || binding.layer != layer
        || binding.drawing != before.editIdentity || binding.drawing != after.editIdentity)
        return false;
    auto const& existing = before.fillsOf(binding.sheet);
    auto const& changed = after.fillsOf(binding.sheet);
    if (existing.size() != changed.size())
        return false;

    int index = binding.index;
    if (index < 0 || index >= existing.size() || existing[index].sourceIdentity != binding.fill) {
        // Follow a uniquely identifiable fill even if its position in the sheet changed.
        index = -1;
        for (int i = 0; i < existing.size(); ++i) {
            if (existing[i].sourceIdentity != binding.fill)
                continue;
            if (index >= 0)
                return false;
            index = i;
        }
    }
    return index >= 0 && changed[index].sourceIdentity == binding.fill
        && ((!existing[index].hidden && changed[index].hidden) || (!existing[index].locked && changed[index].locked));
}

void TextEntry::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        // Enter: the words are done.  With Shift: a new line of them.
        if (event->modifiers() & Qt::ShiftModifier)
            insertPlainText(QStringLiteral("\n"));
        else
            emit returnPressed();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}
