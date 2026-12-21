// Eclipse - bounded in-memory frames for the optional illustrated Storyboard review.
#pragma once

#include <QByteArray>
#include <QSize>
#include <QString>
#include <QVector>
#include <functional>
#include <optional>

struct BoardProject;
struct BoardSpan;

namespace board_review_art {

constexpr qsizetype maxPanels = 48;
constexpr qsizetype maxPayload = 24 * 1024 * 1024;
constexpr qsizetype maxSheet = maxPayload + 4 * 1024 * 1024;

struct Source {
    QString path;
    quint64 volume = 0;
    quint64 object = 0;
    quint64 size = 0;
    qint64 changed = 0;
    qint64 written = 0;
    bool operator==(Source const&) const = default;
};

struct Still {
    QByteArray png64;
    QSize size;
    bool dissolve = false;
};

std::optional<Source> localSource(QString const& path);
QSize imageSize(BoardProject const& project);
QString scopeProblem(BoardProject const& project, QVector<BoardSpan> const& spans, qsizetype first, qsizetype end);
QVector<Still> capture(BoardProject const& project, QVector<BoardSpan> const& spans, qsizetype first, qsizetype end, QString& error);
bool publishNew(QString const& path, QByteArrayView html, Source const& source, std::function<bool()> const& current, QString& error);

} // namespace board_review_art
