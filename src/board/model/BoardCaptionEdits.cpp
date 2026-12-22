#include "board/model/BoardDocument.h"

#include <QStringView>
#include <utility>

namespace {
bool validField(QString const& field)
{
    return !field.isEmpty() && field.size() <= 128;
}

bool matches(QString const& left, QString const& right)
{
    return left.compare(right, Qt::CaseInsensitive) == 0;
}
}

bool BoardDocument::writePanelCaption(BoardPanel& panel, QString const& field, QString const& text)
{
    auto& captions = panel.captions;
    for (qsizetype i = 0; i < captions.size(); ++i) {
        if (!matches(captions[i].field, field))
            continue;
        if (captions[i].text == text)
            return false;
        if (text.isEmpty())
            captions.removeAt(i);
        else
            captions[i].text = text;
        return true;
    }
    if (text.isEmpty())
        return false;
    captions.push_back({field, text});
    return true;
}

bool BoardDocument::setCaption(int shot, int panel, QString const& field, QString const& text, quint64 session)
{
    QString const name = field.trimmed();
    if (!hasPanel(shot, panel) || !validField(name))
        return false;
    bool const addField = !text.isEmpty() && !m_project.captionFields.contains(name, Qt::CaseInsensitive);
    if (addField && m_project.captionFields.size() >= 128)
        return false;
    auto next = m_project;
    if (!writePanelCaption(next.shots[shot].panels[panel], name, text))
        return false;
    if (addField)
        next.captionFields.push_back(name);
    apply(std::move(next), tr("Edit Caption"), session);
    return true;
}

bool BoardDocument::addCaptionField(QString const& field)
{
    QString const name = field.trimmed();
    if (m_path.isEmpty() || !validField(name) || m_project.captionFields.size() >= 128
        || m_project.captionFields.contains(name, Qt::CaseInsensitive))
        return false;
    auto next = m_project;
    next.captionFields.append(name);
    apply(std::move(next), tr("Add Caption Field"));
    return true;
}

bool BoardDocument::removeCaptionField(QString const& field)
{
    if (!m_project.captionFields.contains(field, Qt::CaseInsensitive)
        || Storyboard::defaultCaptionFields().contains(field, Qt::CaseInsensitive))
        return false;
    auto next = m_project;
    next.captionFields.removeIf([&](QString const& name) { return matches(name, field); });
    for (auto& shot : next.shots)
        for (auto& panel : shot.panels)
            panel.captions.removeIf([&](Storyboard::Caption const& caption) { return matches(caption.field, field); });
    apply(std::move(next), tr("Remove Caption Field"));
    return true;
}

int BoardDocument::replaceCaptionText(QString const& find, QString const& replacement, Qt::CaseSensitivity sensitivity, QString* error)
{
    return replaceCaptionText(find, replacement, sensitivity, CaptionReplaceMode::Apply, error);
}

int BoardDocument::replaceCaptionText(QString const& find, QString const& replacement, Qt::CaseSensitivity sensitivity,
                                      CaptionReplaceMode mode, QString* error)
{
    if (error)
        error->clear();
    if (find.isEmpty())
        return 0;
    BoardProject next = m_project;
    int changed = 0;
    qsizetype remainingGrowth = captionCsvLimit;
    qsizetype const extra = replacement.size() - find.size();
    for (auto& shot : next.shots)
        for (auto& panel : shot.panels) {
            for (qsizetype i = panel.captions.size(); i-- > 0;) {
                auto& caption = panel.captions[i];
                qsizetype const first = caption.text.indexOf(find, 0, sensitivity);
                if (first < 0)
                    continue;
                if (extra > 0) {
                    for (qsizetype at = first; at >= 0; at = caption.text.indexOf(find, at + find.size(), sensitivity)) {
                        if (extra > remainingGrowth) {
                            if (error)
                                *error = tr("This replacement would add too much text in one operation.");
                            return -1;
                        }
                        remainingGrowth -= extra;
                    }
                }
                QString text = caption.text;
                text.replace(find, replacement, sensitivity);
                if (text != caption.text) {
                    if (text.isEmpty())
                        panel.captions.removeAt(i);
                    else
                        caption.text = std::move(text);
                    ++changed;
                }
            }
        }
    if (changed > 0) {
        if (next.toBytes(error).isEmpty())
            return -1;
        if (mode == CaptionReplaceMode::Apply)
            apply(std::move(next), tr("Replace Text in Captions"));
    }
    return changed;
}

BoardDocument::CaptionReplacePreview BoardDocument::previewCaptionReplacements(QString const& find, QString const& replacement,
                                                                                Qt::CaseSensitivity sensitivity) const
{
    constexpr qsizetype maxTerms = 4096;
    constexpr qsizetype maxFields = 512;
    constexpr qsizetype maxFieldUnits = 64 * 1024;
    constexpr qsizetype maxPreviewUnits = 1024 * 1024;
    constexpr qsizetype maxScannedUnits = 16 * 1024 * 1024;

    CaptionReplacePreview preview;
    preview.m_owner = this;
    preview.m_revision = m_captionReplaceRevision;
    preview.m_path = m_path;
    preview.m_pack = m_pack;
    auto fail = [&preview](QString const& issue) {
        preview.m_rows.clear();
        preview.m_issue = issue;
        return preview;
    };
    if (!captionReplacementWritable())
        return fail(tr("Open a writable storyboard to replace captions."));
    if (find.isEmpty())
        return fail(tr("Enter the literal text to find."));
    if (find.size() > maxTerms || replacement.size() > maxTerms || !find.isValidUtf16() || !replacement.isValidUtf16()
        || find.contains(QChar::Null) || replacement.contains(QChar::Null))
        return fail(tr("Enter valid text of up to %1 UTF-16 units in each field.").arg(maxTerms));

    if (sensitivity == Qt::CaseSensitive && find == replacement)
        return preview;
    qsizetype scannedUnits = 0, previewUnits = 0;
    for (int shot = 0; shot < m_project.shots.size(); ++shot) {
        auto const& panels = m_project.shots[shot].panels;
        for (int panel = 0; panel < panels.size(); ++panel) {
            for (auto const& caption : panels[panel].captions) {
                auto const& before = caption.text;
                if (before.size() >= maxScannedUnits - scannedUnits)
                    return fail(tr("There is too much caption text to preview safely in one operation."));
                scannedUnits += before.size() + 1;
                qsizetype const first = before.indexOf(find, 0, sensitivity);
                if (first < 0)
                    continue;
                if (before.size() > maxFieldUnits || !before.isValidUtf16())
                    return fail(tr("A matching caption is too long or invalid. Edit it directly or use more specific text."));
                int replacements = 0;
                qsizetype matches = 0;
                for (qsizetype at = first; at >= 0; at = before.indexOf(find, at + find.size(), sensitivity)) {
                    ++matches;
                    if (QStringView(before).sliced(at, find.size()) != QStringView(replacement))
                        ++replacements;
                }
                if (replacements == 0)
                    continue;
                qsizetype const size = before.size() + matches * (replacement.size() - find.size());
                if (size > maxFieldUnits)
                    return fail(tr("A replacement caption would be too long. Use shorter replacement text."));
                if (preview.m_rows.size() >= maxFields || previewUnits + before.size() + size > maxPreviewUnits)
                    return fail(tr("Too many matching captions to preview together. Use more specific text."));
                QString after = before;
                after.replace(find, replacement, sensitivity);
                preview.m_rows.push_back({shot, panel, caption.field, before, std::move(after), replacements});
                previewUnits += before.size() + size;
            }
        }
    }
    return preview;
}
