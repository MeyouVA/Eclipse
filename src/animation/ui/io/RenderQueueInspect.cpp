// Eclipse - inspect saved scene headers without opening an editor, sidecars, or linked media.
#include "animation/ui/io/RenderQueueInspect.h"

#include "formats/archive/Zip.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace render_queue {
namespace {

QString tr(char const* text) { return QCoreApplication::translate("RenderQueueReview", text); }

constexpr qint64 headerLimit = 32 * 1024 * 1024;

QByteArray unpackHeader(QByteArray const& bytes, quint32 length)
{
    int const cmf = quint8(bytes[8]), flg = quint8(bytes[9]);
    if ((cmf & 0x0f) != 8 || (cmf >> 4) > 7 || ((cmf * 256 + flg) % 31) != 0 || (flg & 0x20))
        return {};
    bool ok = false;
    QByteArray const data = Zip::inflateBounded(bytes.mid(10, bytes.size() - 14), qsizetype(length), &ok);
    if (!ok || data.size() != qsizetype(length))
        return {};
    quint32 a = 1, b = 0;
    for (char byte : data) {
        a = (a + quint8(byte)) % 65521u;
        b = (b + a) % 65521u;
    }
    return ((b << 16) | a) == qFromBigEndian<quint32>(bytes.constData() + bytes.size() - 4) ? data : QByteArray();
}

}

Location localLocation(QString const& path)
{
    QString const raw = QDir::fromNativeSeparators(path);
    if (raw.isEmpty() || QDir::isRelativePath(raw) || raw.startsWith(QLatin1String("//")) || raw.contains(QChar::Null)
        || raw.split(u'/').contains(QStringLiteral("..")))
        return Location::NotInspected;
    QString clean = QDir::cleanPath(raw);
    QString part;
#ifdef Q_OS_WIN
    if (clean.size() < 3 || !clean[0].isLetter() || clean[1] != u':' || clean[2] != u'/')
        return Location::NotInspected;
    part = clean.left(3);
    clean.remove(0, 3);
    QString const nativeRoot = QDir::toNativeSeparators(part);
    UINT const type = GetDriveTypeW(reinterpret_cast<wchar_t const*>(nativeRoot.utf16()));
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_RAMDISK)
        return Location::NotInspected;
    static QRegularExpression const reserved(QStringLiteral("^(?:CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³]|CONIN\\$|CONOUT\\$)$"),
                                             QRegularExpression::CaseInsensitiveOption);
    static QRegularExpression const unfit(QStringLiteral("[<>:\"|?*\\x00-\\x1f]"));
#else
    part = QStringLiteral("/");
    clean.remove(0, 1);
#endif
    const QStringList components = clean.split(u'/', Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < components.size(); ++i) {
        QString const& component = components[i];
#ifdef Q_OS_WIN
        if (component.endsWith(u'.') || component.endsWith(u' ') || unfit.match(component).hasMatch()
            || reserved.match(component.section(u'.', 0, 0).trimmed()).hasMatch())
            return Location::NotInspected;
#endif
        if (!part.endsWith(u'/'))
            part += u'/';
        part += component;
#ifdef Q_OS_WIN
        QString const native = QDir::toNativeSeparators(part);
        DWORD const attrs = GetFileAttributesW(reinterpret_cast<wchar_t const*>(native.utf16()));
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            DWORD const why = GetLastError();
            return why == ERROR_FILE_NOT_FOUND || why == ERROR_PATH_NOT_FOUND ? Location::Missing : Location::Unavailable;
        }
        if (attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE))
            return Location::NotInspected;
        bool const folder = attrs & FILE_ATTRIBUTE_DIRECTORY;
#else
        QFileInfo const info(part);
        if (info.isSymLink())
            return Location::NotInspected;
        if (!info.exists())
            return Location::Missing;
        bool const folder = info.isDir();
        if (!folder && !info.isFile())
            return Location::NotInspected;
#endif
        if (!folder)
            return i + 1 == components.size() ? Location::File : Location::ParentIsFile;
    }
    return Location::Folder;
}

QString comparablePath(QString const& path)
{
#ifdef Q_OS_WIN
    return path.toCaseFolded();
#else
    return path;
#endif
}

SceneHeader readSceneHeader(QString const& path, qint64& remaining, bool fingerprint)
{
    auto issue = [](QString const& text) { SceneHeader header; header.issue = text; return header; };
    QString const suffix = QFileInfo(path).suffix().toLower();
    if (suffix != QLatin1String("ecl") && suffix != QLatin1String("eclipse"))
        return issue(tr("Only saved .ecl and .eclipse scene files are inspected."));
    switch (localLocation(path)) {
    case Location::File: break;
    case Location::Missing: return issue(tr("Scene file is missing."));
    case Location::Folder:
    case Location::ParentIsFile: return issue(tr("The scene path is not a file."));
    case Location::NotInspected: return issue(tr("Scene path was not inspected (relative, nonlocal, linked or special location)."));
    case Location::Unavailable: return issue(tr("Scene path could not be read."));
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return issue(tr("Scene file could not be read: %1").arg(file.errorString()));
    qint64 const limit = std::min(headerLimit, remaining);
    if (file.size() > limit)
        return issue(tr("Scene header not inspected: review size limit."));
    QByteArray bytes = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError)
        return issue(tr("Scene file could not be read: %1").arg(file.errorString()));
    if (bytes.size() > limit) {
        remaining -= limit;
        return issue(tr("Scene header not inspected: review size limit."));
    }
    remaining -= bytes.size();
    QByteArray const digest = fingerprint ? QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) : QByteArray();
    if (bytes.startsWith("ECLZ")) {
        if (bytes.size() <= 14)
            return issue(tr("Packed scene header is damaged."));
        quint32 const length = qFromBigEndian<quint32>(bytes.constData() + 4);
        if (qint64(length) > std::min(headerLimit, remaining))
            return issue(tr("Scene header not inspected: review size limit."));
        remaining -= length;
        bytes = unpackHeader(bytes, length);
        if (bytes.isEmpty())
            return issue(tr("Packed scene header is damaged."));
    }
    QJsonDocument const doc = QJsonDocument::fromJson(bytes);
    QJsonObject const header = doc.object();
    if (header["format"].toString() != QLatin1String("eclipse-scene"))
        return issue(tr("Not a readable Eclipse scene header."));
    if (header["version"].toInt() > 3)
        return issue(tr("Scene was saved by a newer version of Eclipse."));
    return {{std::max(1, header["width"].toInt(1920)), std::max(1, header["height"].toInt(1080))},
            std::max(1, header["frames"].toInt(24)), std::clamp(header["fps"].toDouble(24.0), 1.0, 240.0), {}, digest};
}

}
