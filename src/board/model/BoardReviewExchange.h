// Eclipse - the bounded, data-only exchange of manual marks for one exact Storyboard cut.
#pragma once

#include "board/model/BoardContent.h"

#include <QByteArray>
#include <optional>

struct BoardProject;

namespace BoardReviewExchange {
using Status = BoardPanel::ReviewStatus;
inline constexpr qsizetype maxPanels = 512;
inline constexpr qsizetype maxBytes = 64 * 1024;

struct Mark {
    QString panelId;
    Status status;
    bool operator==(Mark const&) const = default;
};

struct Packet {
    QString family;
    QByteArray cut;
    QVector<Mark> marks;
    bool operator==(Packet const&) const = default;
};

struct Row {
    enum class Action { Apply, AlreadySet, KeepLocal };
    int scene, panel;
    QString panelId;
    Status current, proposed;
    Action action;
    bool operator==(Row const&) const = default;
};

struct Preview {
    QString issue;
    QVector<Row> rows;
    bool operator==(Preview const&) const = default;
};

bool validId(QString const& id);
QString newId();
bool hasIdentities(BoardProject const& project);
QString setupProblem(BoardProject const& project);
QByteArray exportMarks(BoardProject const& project, QString* error);
std::optional<Packet> parse(QByteArray const& bytes, QString* error);
Preview inspect(BoardProject const& project, Packet const& packet);
}
