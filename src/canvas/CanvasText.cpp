// Eclipse - the Camera view: the Text tool.
#include "canvas/Canvas.h"

#include <QFontInfo>
#include <QGlyphRun>
#include <QPainterPath>
#include <QRawFont>
#include <QTextBoundaryFinder>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>

#include <cmath>
#include <numeric>

#include "model/document/Commands.h"
#include "model/geometry/Deform.h"
#include "canvas/TextEntry.h"

namespace {

struct OutlineLine {
    QString text;
    QFont font;
    QPointF offset;
};

enum class Justification { Placed, Legacy };

QVector<OutlineLine> outlineLines(QString const& text, QFont font, int alignment, double spacing, int kerning, double indent,
                                  Justification mode = Justification::Placed)
{
    // Use the same shaped lines to create text and to identify the outlines when breaking it apart.
    font.setLetterSpacing(QFont::PercentageSpacing, kerning);
    QFontMetricsF const metrics(font);
    QStringList const lines = text.split(QLatin1Char('\n'));
    bool const justify = alignment == 3 && mode == Justification::Placed;
    double const firstIndent = alignment == 0 || alignment == 3 ? indent : 0.0;
    struct Width {
        QString words;
        double advance = 0.0;
        double leftPadding = 0.0;
    };
    QVector<Width> measured;
    measured.reserve(lines.size());
    double widest = 0.0;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        QString const& line = lines[i];
        Width row{line};
        if (justify) {
            // A line's visual leading blanks keep their own width, but its trailing blanks do not
            // set the right margin. Keep the original string in the editable text.
            qsizetype first = 0, last = line.size();
            while (first < last && line[first] == QLatin1Char(' '))
                ++first;
            while (last > first && line[last - 1] == QLatin1Char(' '))
                --last;
            if (first != 0 || last != line.size()) {
                row.words = line.mid(first, last - first);
                if (!row.words.isEmpty()) {
                    QString const padding = row.words.isRightToLeft() ? line.sliced(last) : line.first(first);
                    row.leftPadding = metrics.horizontalAdvance(padding);
                }
            }
        }
        row.advance = metrics.horizontalAdvance(row.words);
        if (!justify || !row.words.isEmpty())
            widest = std::max(widest, row.advance + row.leftPadding + (justify && i == 0 ? firstIndent : 0.0));
        measured.push_back(std::move(row));
    }

    QFont unit = font;
    unit.setWordSpacing(font.wordSpacing() + 1.0);
    QFontMetricsF const withExtraSpace(unit);
    QVector<OutlineLine> result;
    result.reserve(lines.size());
    for (qsizetype i = 0; i < lines.size(); ++i) {
        Width const& row = measured[i];
        double shift = (alignment == 1 ? -row.advance / 2.0 : alignment == 2 ? -row.advance : 0.0) + (i == 0 ? firstIndent : 0.0);
        QString words = lines[i];
        QFont set = font;
        if (alignment == 3 && i + 1 < lines.size()) {
            if (justify) {
                double const slack = widest - (shift + row.leftPadding + row.advance);
                if (slack > 0.0 && row.words.contains(QLatin1Char(' '))) {
                    // Qt adds word spacing to the gap between words, not to every space in a run.
                    double const gaps = withExtraSpace.horizontalAdvance(row.words) - row.advance;
                    if (gaps > 0.0) {
                        set.setWordSpacing(font.wordSpacing() + slack / gaps);
                        shift += row.leftPadding;
                        words = row.words;
                    }
                }
            } else {
                // Older saved outlines were placed using the unindented advance and raw space count.
                int const gaps = int(words.trimmed().count(QLatin1Char(' ')));
                if (gaps > 0 && widest > row.advance)
                    set.setWordSpacing((widest - row.advance) / gaps);
            }
        }
        result.push_back({std::move(words), set, QPointF(shift, i * metrics.lineSpacing() * spacing)});
    }
    return result;
}

struct ShapedPart {
    QString text;
    QPointF baseline;
    QVector<QPolygonF> outlines;
};

QVector<ShapedPart> shapedParts(OutlineLine const& line)
{
    if (line.text.isEmpty())
        return {};
    QTextLayout layout(line.text, line.font);
    QTextOption options;
    options.setAlignment(Qt::AlignLeft | Qt::AlignAbsolute);
    options.setWrapMode(QTextOption::NoWrap);
    layout.setTextOption(options);
    layout.beginLayout();
    QTextLine measured = layout.createLine();
    if (measured.isValid())
        measured.setNumColumns(int(line.text.size()));
    layout.endLayout();
    if (!measured.isValid())
        return {};

    struct Glyph { qsizetype cluster; QPointF at; QPainterPath path; };
    QVector<Glyph> glyphs;
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, line.text);
    for (QGlyphRun const& run : measured.glyphRuns(0, -1, QTextLayout::RetrieveGlyphIndexes | QTextLayout::RetrieveGlyphPositions | QTextLayout::RetrieveStringIndexes)) {
        auto const indices = run.stringIndexes();
        auto const positions = run.positions();
        auto const ids = run.glyphIndexes();
        QRawFont const font = run.rawFont();
        if (!font.isValid() || indices.size() != positions.size() || indices.size() != ids.size())
            return {};
        for (qsizetype i = 0; i < ids.size(); ++i) {
            if (indices[i] < 0 || indices[i] >= line.text.size())
                return {};
            graphemes.setPosition(indices[i]);
            qsizetype const cluster = graphemes.isAtBoundary() ? indices[i] : graphemes.toPreviousBoundary();
            if (cluster < 0)
                return {};
            QPointF const at = positions[i] + line.offset - QPointF(0, measured.ascent());
            glyphs.push_back({cluster, at, font.pathForGlyph(ids[i])});
        }
    }
    std::stable_sort(glyphs.begin(), glyphs.end(), [](Glyph const& a, Glyph const& b) { return a.cluster < b.cluster; });
    QVector<ShapedPart> result;
    for (qsizetype first = 0; first < glyphs.size();) {
        qsizetype next = first + 1;
        while (next < glyphs.size() && glyphs[next].cluster == glyphs[first].cluster)
            ++next;
        qsizetype const start = glyphs[first].cluster;
        qsizetype const end = next < glyphs.size() ? glyphs[next].cluster : line.text.size();
        // One cluster may be several characters of a ligature or several glyphs of one grapheme.
        ShapedPart part{line.text.mid(start, end - start), QPointF(glyphs[first].at.x(), line.offset.y()), {}};
        for (qsizetype i = first; i < next; ++i) {
            part.baseline.setX(std::min(part.baseline.x(), glyphs[i].at.x()));
            glyphs[i].path.translate(glyphs[i].at);
            for (QPolygonF const& outline : glyphs[i].path.toSubpathPolygons())
                if (outline.size() >= 3)
                    part.outlines.push_back(outline);
        }
        if (!part.outlines.isEmpty())
            result.push_back(std::move(part));
        first = next;
    }
    return result;
}

}  // namespace


// ---- text ---------------------------------------------------------------------------------

void Canvas::beginText(QPointF widgetPos, QPointF layerPos, QString const& words, int editedFill)
{
    m_textAt = layerPos;
    m_textEdit = editedFill;
    m_textEntry = new TextEntry(this);
    m_textEntry->setObjectName(QStringLiteral("TextEntry"));
    if (editedFill >= 0)
        if (Drawing const* const drawing = realDrawing())
            m_textEntry->bindFill(*m_document, m_document->scene().layers[m_layer].id, sheetOf(m_art), editedFill, *drawing);
    // As big on the screen as the words will be.
    QFont font = m_textFont;
    font.setPixelSize(std::clamp(int(m_textFont.pixelSize() * m_zoom + 0.5), 8, 200));
    m_textEntry->setFont(font);
    m_textEntry->setStyleSheet(QStringLiteral("QPlainTextEdit { background: rgba(255, 255, 255, 215); color: black; border: 1px solid #2a9bb0; }"));
    QFontMetrics const metrics(font);
    // The line of the first letters is where the click was; the lines after it go under it.
    m_textEntry->move(int(widgetPos.x()) - 3, int(widgetPos.y()) - metrics.ascent() - 3);
    connect(m_textEntry, &TextEntry::returnPressed, this, [this] { endText(true); });
    m_textEntry->setText(words);
    // It grows with what is typed: a line more for every line of words.
    TextEntry* const entry = m_textEntry;
    entry->fit(160);
    connect(entry, &QPlainTextEdit::textChanged, entry, [entry] { entry->fit(160); });
    m_textEntry->installEventFilter(this);
    m_textEntry->show();
    emit textEntryOpened();
    m_textEntry->setFocus();
}

QPlainTextEdit* Canvas::textEntryEditor() const { return m_textEntry; }

void Canvas::discardTextEntry() { endText(false); }

bool Canvas::commitTextEntry()
{
    if (!m_textEntry)
        return true;
    if (!canEditDrawing())
        return false;
    endText(true);
    return true;
}

std::optional<Canvas::TextArtwork> Canvas::textEntryArtwork() const
{
    if (!m_textEntry || !canEditDrawing())
        return std::nullopt;
    QString text = m_textEntry->text();
    text.replace(QChar(kLineBreak), QLatin1Char('\n'));
    return makeTextArtwork(m_textAt, text);
}

void Canvas::endText(bool keep)
{
    if (!m_textEntry)
        return;
    TextEntry* const entry = m_textEntry;
    m_textEntry = nullptr;
    QString text = entry->text();
    text.replace(QChar(kLineBreak), QLatin1Char('\n'));     // (the mark an older entry showed for a new line)
    entry->hide();
    entry->setObjectName(QString());  // it is on its way out: not the entry to look for any more
    entry->deleteLater();
    setFocus();
    if (keep)
        addText(m_textAt, text);
    m_textEdit = -1;
}

void Canvas::addText(QPointF layerPos, QString const& text)
{
    if (auto const artwork = makeTextArtwork(layerPos, text); artwork && artwork->drawing)
        commitDrawing(*artwork->drawing, artwork->undoLabel);
}

std::optional<Canvas::TextArtwork> Canvas::makeTextArtwork(QPointF layerPos, QString const& text) const
{
    Scene const& scene = m_document->scene();
    if (text.trimmed().isEmpty() || m_layer < 0 || m_layer >= scene.layers.size() || !scene.layers[m_layer].holdsDrawings()
        || scene.layers[m_layer].locked)
        return std::nullopt;
    QPainterPath path;
    double const spacing = m_textSpacing / 100.0;
    for (OutlineLine const& line : outlineLines(text, m_textFont, m_textAlign, spacing, m_textKerning, m_textIndent))
        path.addText(layerPos + line.offset, line.font, line.text);
    Fill letters;
    for (QPolygonF const& outline : path.toSubpathPolygons())
        if (outline.size() >= 3)
            letters.outlines.push_back(outline);
    if (letters.outlines.isEmpty())
        return std::nullopt;
    letters.swatch = m_swatch;
    letters.color = scene.resolve(m_swatch, Qt::black);
    letters.text = text;
    letters.textFont = m_textFont.toString();
    letters.textAt = layerPos;
    letters.textAlign = m_textAlign;
    letters.textSpacing = spacing;
    letters.textKerning = m_textKerning;
    letters.textIndent = m_textIndent;
    Drawing edited = currentDrawing() ? *currentDrawing() : Drawing();
    if (m_textEdit >= 0 && m_textEdit < edited.fills.size() && !edited.fills[m_textEdit].text.isEmpty()) {
        // Words taken up again: the new ones stand in their place, in their colour.
        Fill const& old = edited.fills[m_textEdit];
        if (old.text == text && old.textFont == letters.textFont && old.textAlign == letters.textAlign && old.textSpacing == letters.textSpacing
            && old.textKerning == letters.textKerning && old.textIndent == letters.textIndent)
            return TextArtwork{};     // nothing was changed
        letters.swatch = old.swatch;
        letters.color = old.color;
        letters.group = old.group;
        if (!old.textShape.isIdentity()) {
            // Words that were scaled, turned or leaned are set again the same way, about the place they stand.
            QTransform const shaped = QTransform::fromTranslate(-layerPos.x(), -layerPos.y()) * old.textShape * QTransform::fromTranslate(layerPos.x(), layerPos.y());
            for (QPolygonF& outline : letters.outlines)
                outline = shaped.map(outline);
            letters.textShape = old.textShape;
        }
        edited.fills[m_textEdit] = letters;
        return TextArtwork{std::move(edited), tr("Edit Text")};
    }
    edited.fills.push_back(letters);
    return TextArtwork{std::move(edited), tr("Text")};
}

namespace canvas_text {

namespace {

QVector<Fill> textAsContour(Fill const& fill)
{
    auto pieces = fill.pieces({int(fill.outlines.size())});
    pieces.front().giveContours(0.5);
    return pieces;
}

QVector<Fill> attributeOutlines(Fill const& fill, QVector<OutlineLine> const& lines)
{
    QVector<ShapedPart> parts;
    qsizetype size = 0;
    for (OutlineLine const& line : lines)
        for (ShapedPart& part : shapedParts(line)) {
            size += part.outlines.size();
            parts.push_back(std::move(part));
        }
    if (size != fill.outlines.size())
        return {};
    if (parts.size() == 1)
        return textAsContour(fill);

    // Attribute the contours the user already has, never redraw them from the font. If a font has changed
    // or cannot reproduce those outlines, the caller still has the existing fallback.
    constexpr double match = 0.02;  // saved text outlines are rounded to 0.01 scene units
    auto near = [](QPointF a, QPointF b) { return std::abs(a.x() - b.x()) <= match && std::abs(a.y() - b.y()) <= match; };
    auto sameOutline = [&](QPolygonF const& saved, QPolygonF const& expected, QPointF shift = {}) {
        return saved.size() == expected.size()
               && std::equal(saved.cbegin(), saved.cend(), expected.cbegin(), [&](QPointF a, QPointF b) { return near(a, b + shift); });
    };
    QVector<double> lefts;
    lefts.reserve(size);
    for (QPolygonF const& outline : fill.outlines)
        lefts.push_back(outline.boundingRect().left());
    QVector<qsizetype> byLeft(size);
    std::iota(byLeft.begin(), byLeft.end(), qsizetype(0));
    std::sort(byLeft.begin(), byLeft.end(), [&](qsizetype a, qsizetype b) { return lefts[a] < lefts[b]; });
    QVector<bool> used(size, false);
    QTransform const placed = fill.textShape * QTransform::fromTranslate(fill.textAt.x(), fill.textAt.y());
    QPointF const advance = placed.map(QPointF(1, 0)) - fill.textAt;
    double const advanceSquared = QPointF::dotProduct(advance, advance);
    bool roundedRun = false;
    QVector<Fill> made;
    made.reserve(parts.size());
    for (ShapedPart const& part : std::as_const(parts)) {
        QVector<qsizetype> outlines;
        outlines.reserve(part.outlines.size());
        QPointF shift;
        for (QPolygonF const& expected : part.outlines) {
            QPolygonF const polygon = placed.map(expected);
            double const left = polygon.boundingRect().left() + shift.x();
            double const search = match + (outlines.isEmpty() ? std::abs(advance.x()) : 0.0);
            auto const start = std::lower_bound(byLeft.cbegin(), byLeft.cend(), left - search,
                                                 [&](qsizetype i, double x) { return lefts[i] < x; });
            qsizetype found = -1;
            QPointF fitted;
            double closest = 0.0;
            for (auto at = start; at != byLeft.cend() && lefts[*at] <= left + search; ++at) {
                QPolygonF const& saved = fill.outlines[*at];
                if (used[*at] || saved.size() != polygon.size())
                    continue;
                QPointF candidate = shift;
                if (outlines.isEmpty() && !near(saved.first(), polygon.first())) {
                    // The painter and text layout can place a bidirectional run a pixel apart. Only allow
                    // a small uniform translation along the baseline, verified against the original below.
                    if (advanceSquared <= 1e-12)
                        continue;
                    candidate = saved.first() - polygon.first();
                    double const along = QPointF::dotProduct(candidate, advance) / advanceSquared;
                    if (std::abs(along) > 1.0 + match / std::sqrt(advanceSquared) || !near(candidate, advance * along))
                        continue;
                }
                double const distance = QPointF::dotProduct(candidate, candidate);
                if ((found < 0 || distance < closest) && sameOutline(saved, polygon, candidate)) {
                    found = *at;
                    closest = distance;
                    fitted = candidate;
                }
            }
            if (found < 0)
                return {};
            if (outlines.isEmpty()) {
                shift = fitted;
                roundedRun = roundedRun || !shift.isNull();
            }
            used[found] = true;
            outlines.push_back(found);
        }
        std::sort(outlines.begin(), outlines.end());
        Fill piece = fill;
        piece.outlines.clear();
        piece.contours.clear();
        for (qsizetype i : std::as_const(outlines)) {
            piece.outlines.push_back(fill.outlines[i]);
            if (fill.contours.size() == size)
                piece.contours.push_back(fill.contours[i]);
        }
        piece.text = part.text;
        piece.textAt = placed.map(part.baseline) + shift;
        piece.textAlign = 0;
        piece.textIndent = 0.0;  // the indentation is already in its position
        made.push_back(std::move(piece));
    }
    if (roundedRun) {
        // Accept the rounding difference only if the stored drawing actually matches the painter's layout.
        QPainterPath path;
        for (OutlineLine const& line : lines)
            path.addText(fill.textAt + line.offset, line.font, line.text);
        QTransform const shaped = QTransform::fromTranslate(-fill.textAt.x(), -fill.textAt.y()) * placed;
        qsizetype index = 0;
        for (QPolygonF const& outline : path.toSubpathPolygons()) {
            if (outline.size() < 3)
                continue;
            if (index >= size || !sameOutline(fill.outlines[index++], shaped.map(outline)))
                return {};
        }
        if (index != size)
            return {};
    }
    return made;
}

}  // namespace

QVector<Fill> shapedPieces(Fill const& fill)
{
    if (fill.outlines.isEmpty() || fill.text.isEmpty())
        return {};
    // A previously separated grapheme may have been shaped by adjacent letters. Keep its rings together
    // when turning it into a contour, even if it would have had a different shape on its own.
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, fill.text);
    if (graphemes.toNextBoundary() == fill.text.size())
        return textAsContour(fill);
    QFont font;
    if (!font.fromString(fill.textFont) || QFontInfo(font).family().isEmpty())
        return {};
    auto const lines = outlineLines(fill.text, font, fill.textAlign, fill.textSpacing, fill.textKerning, fill.textIndent);
    auto parts = attributeOutlines(fill, lines);
    if (!parts.isEmpty() || fill.textAlign != 3 || lines.size() < 2)
        return parts;

    // Files already store their outlines. Recognize an older justified layout without moving its points.
    auto const legacy = outlineLines(fill.text, font, fill.textAlign, fill.textSpacing, fill.textKerning, fill.textIndent, Justification::Legacy);
    if (std::equal(lines.cbegin(), lines.cend(), legacy.cbegin(), [](OutlineLine const& a, OutlineLine const& b) {
            return a.text == b.text && a.offset == b.offset && a.font.wordSpacing() == b.font.wordSpacing();
        }))
        return {};
    return attributeOutlines(fill, legacy);
}

}  // namespace canvas_text
