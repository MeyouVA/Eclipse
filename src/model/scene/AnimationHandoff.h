// Eclipse - data-only index for a Storyboard range exported as separately editable Animation scenes.
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace animation_handoff {

inline constexpr char manifestFile[] = "handoff.json";
inline constexpr int maxScenes = 24;
inline constexpr int maxFrames = 120000;
inline constexpr int maxManifestBytes = 16 * 1024;

struct Shot {
    int ordinal = 0;
    qint64 boardFirst = 0;
    int frames = 0;
    QByteArray digest;

    qint64 boardLast() const { return boardFirst + frames - 1; }
};

inline QString padded(int number) { return QStringLiteral("%1").arg(number, 4, 10, QChar(u'0')); }
inline QString sceneStem(int number) { return QStringLiteral("Scene-") + padded(number); }

inline QString scenePath(int number)
{
    QString const leaf = sceneStem(number);
    return leaf + u'/' + leaf + QStringLiteral(".ecl");
}

inline QByteArray encode(QVector<Shot> const& shots)
{
    QJsonArray rows;
    for (Shot const& shot : shots)
        rows.append(QJsonObject{{"ordinal", shot.ordinal}, {"boardFirst", shot.boardFirst}, {"frames", shot.frames},
                                {"sha256", QString::fromLatin1(shot.digest.toHex())}});
    return QJsonDocument(QJsonObject{{"format", "eclipse-animation-handoff"}, {"version", 1}, {"shots", rows}}).toJson(QJsonDocument::Compact);
}

inline QVector<Shot> decode(QByteArray const& bytes)
{
    if (bytes.isEmpty() || bytes.size() > maxManifestBytes)
        return {};
    QJsonObject const manifest = QJsonDocument::fromJson(bytes).object();
    if (manifest.size() != 3 || manifest["format"].toString() != QLatin1String("eclipse-animation-handoff") || manifest["version"].toInt() != 1)
        return {};
    QJsonArray const rows = manifest["shots"].toArray();
    if (rows.isEmpty() || rows.size() > maxScenes)
        return {};
    QVector<Shot> out;
    int total = 0;
    for (QJsonValue const& row : rows) {
        QJsonObject const record = row.toObject();
        if (record.size() != 4)
            return {};
        QByteArray const hex = record["sha256"].toString().toLatin1();
        Shot const shot{record["ordinal"].toInt(), record["boardFirst"].toInteger(), record["frames"].toInt(), QByteArray::fromHex(hex)};
        if (shot.ordinal < 1 || shot.boardFirst < 1 || shot.boardFirst > 0xffffffffLL || shot.frames < 1 || shot.frames > maxFrames - total
            || shot.boardLast() > 0xffffffffLL || shot.digest.size() != 32 || shot.digest.toHex() != hex)
            return {};
        if (!out.isEmpty() && (shot.ordinal != qint64(out.back().ordinal) + 1 || shot.boardFirst != out.back().boardLast() + 1))
            return {};
        total += shot.frames;
        out.append(shot);
    }
    return out;
}

}
