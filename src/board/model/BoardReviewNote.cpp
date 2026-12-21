#include "board/model/BoardReviewNote.h"

#include <QCoreApplication>

namespace BoardReviewNote {
std::optional<QString> fromText(QStringView text, QString* problem)
{
    if (problem)
        problem->clear();
    auto const fail = [problem](char const* why) -> std::optional<QString> {
        if (problem)
            *problem = QCoreApplication::translate("BoardReviewNote", why);
        return std::nullopt;
    };
    constexpr auto lengthError = "A review note can contain at most 2,000 characters.";
    if (text.size() > 2 * maxCharacters)
        return fail(lengthError);

    qsizetype characters = 0;
    QString result;
    result.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        auto const c = text[i];
        if (++characters > maxCharacters)
            return fail(lengthError);
        if (c == u'\r' || c == u'\x85' || c == u'\x2028' || c == u'\x2029') {
            if (c == u'\r' && i + 1 < text.size() && text[i + 1] == u'\n')
                ++i;
            result += u'\n';
        } else if (c.isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
            result += c;
            result += text[++i];
        } else if (c.isSurrogate() || (c.unicode() < 0x20 && c != u'\n' && c != u'\t')
                   || (c.unicode() >= 0x7f && c.unicode() <= 0x9f)) {
            return fail("A review note must be plain text without control characters other than tabs and line breaks.");
        } else
            result += c;
    }
    return result.trimmed().isEmpty() ? QString() : result;
}
}
