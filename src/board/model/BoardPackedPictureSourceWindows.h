// Eclipse - non-persistent ownership of an already-open, freshly unpacked storyboard.
#pragma once

#include "board/model/BoardArchive.h"
#include "platform/LocalFilesWindows.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>

namespace BoardPackedPicture {
namespace Local = local_files_windows;

struct File {
    Local::Handle handle;
    Local::Stamp stamp;

    bool unchanged() const;
};

inline bool onlyDataStream(Local::Handle const& file)
{
    alignas(FILE_STREAM_INFO) std::byte bytes[256]{};
    if (!file || !GetFileInformationByHandleEx(file.ptr, FileStreamInfo, bytes, sizeof bytes))
        return false;
    auto const& stream = *reinterpret_cast<FILE_STREAM_INFO const*>(bytes);
    constexpr wchar_t name[] = L"::$DATA";
    return !stream.NextEntryOffset && stream.StreamNameLength == sizeof(name) - sizeof(wchar_t)
        && std::memcmp(stream.StreamName, name, stream.StreamNameLength) == 0;
}

inline bool File::unchanged() const
{
    return Local::inspect(handle, false) == stamp && onlyDataStream(handle);
}

inline std::optional<File> fileAt(Local::Handle const& dir, QString const& leaf, DWORD volume, bool lock = false)
{
    // The live QLockFile already owns the lock. Its handle still needs to be able
    // to close and remove the file if a nested UI event leaves the project.
    auto file = lock ? Local::openAt(dir, leaf, false, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)
                     : Local::openAt(dir, leaf, false, FILE_READ_DATA);
    auto const stamp = Local::inspect(file, false);
    if (!stamp || stamp->id.volume != volume || !stamp->size || !onlyDataStream(file))
        return std::nullopt;
    return File{std::move(file), *stamp};
}

struct Endpoint {
    Local::Directory parent;
    QString leaf;
    File file;
};

inline std::optional<Endpoint> endpoint(QString const& path, QStringView suffix)
{
    auto parts = Local::absolute(path);
    if (!parts || parts->parts.isEmpty() || !parts->parts.last().endsWith(suffix, Qt::CaseInsensitive))
        return std::nullopt;
    auto leaf = parts->parts.takeLast();
    auto parent = Local::directory(*parts);
    if (!parent)
        return std::nullopt;
    auto file = fileAt(parent->leaf(), leaf, parent->identity().volume);
    if (!file)
        return std::nullopt;
    return Endpoint{std::move(*parent), std::move(leaf), std::move(*file)};
}

struct ArtworkStamp {
    QStringList names;
    std::vector<Local::Identity> folders;
    std::vector<Local::Stamp> files;
    bool operator==(ArtworkStamp const&) const = default;
};

struct ArtworkPins {
    ArtworkStamp stamps;
    std::vector<Local::Handle> folders;
    std::vector<File> files;

    bool unchanged() const
    {
        return std::all_of(files.cbegin(), files.cend(), [](File const& file) { return file.unchanged(); });
    }
};

inline std::optional<ArtworkPins> pinArtwork(Endpoint const& project, QStringList const& names)
{
    // These are only the exact files the regular folder writer just produced.
    // Do not enumerate the cache or follow any paths from an independently edited manifest.
    if (names.size() > 4096)
        return std::nullopt;
    ArtworkPins pinned;
    pinned.stamps.names = names;
    if (names.isEmpty())
        return pinned;
    auto const volume = project.parent.identity().volume;
    auto const holdDir = [&](Local::Handle const& dir, QString const& name) {
        auto child = Local::openAt(dir, name, true, FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE);
        auto const info = Local::inspect(child, true);
        if (!info || info->id.volume != volume)
            return false;
        pinned.stamps.folders.push_back(info->id);
        pinned.folders.push_back(std::move(child));
        return true;
    };
    if (!holdDir(project.parent.leaf(), QStringLiteral("elements")))
        return std::nullopt;

    size_t drawings = 0, pictures = 0;
    for (auto const& name : names) {
        bool const drawing = BoardProjectFolder::drawingAssetPattern().match(name).hasMatch();
        if (!drawing && !BoardProjectFolder::pictureAssetPattern().match(name).hasMatch())
            return std::nullopt;
        auto& index = drawing ? drawings : pictures;
        if (!index) {
            index = pinned.folders.size();
            if (!holdDir(pinned.folders.front(), drawing ? QStringLiteral("drawings") : QStringLiteral("pictures")))
                return std::nullopt;
        }
        auto file = fileAt(pinned.folders[index], name.section(u'/', -1), volume);
        if (!file)
            return std::nullopt;
        pinned.stamps.files.push_back(file->stamp);
        pinned.files.push_back(std::move(*file));
    }
    return pinned;
}

struct Working {
    Endpoint project;
    File marker;
    ArtworkPins artwork;

    Local::Identity cacheRoot() const { return project.parent.ids[project.parent.ids.size() - 3]; }
};

inline std::optional<Working> working(QString const& archive, QString const& path, QStringList const& assets, std::optional<bool> committed = {})
{
    auto const parts = Local::absolute(path);
    if (!parts || parts->parts.size() < 4)
        return std::nullopt;
    auto const dirs = parts->parts.size();
    auto const& projectName = parts->parts[dirs - 2];
    auto const& slot = parts->parts[dirs - 3];
    if (parts->parts[dirs - 4] != u"Board Pack Cache" || slot.size() != 24
        || parts->parts.last() != projectName + QStringLiteral(".ecb"))
        return std::nullopt;

    auto project = endpoint(path, u".ecb");
    if (!project)
        return std::nullopt;
    auto const& parent = project->parent;
    auto marker = fileAt(parent.chain[parent.chain.size() - 2], QStringLiteral("pack.json"), parent.identity().volume);
    if (!marker || marker->stamp.size > 64 * 1024)
        return std::nullopt;
    auto const json = QJsonDocument::fromJson(Local::read(marker->handle, marker->stamp.size)).object();
    if (!marker->unchanged() || json.size() != 5 || json["format"].toString() != u"eclipse-board-pack-cache"
        || json["version"].toInt() != 1 || json["pack"].toString() != archive
        || json["project"].toString() != projectName + u'/' + project->leaf || !json["committed"].isBool()
        || (committed && json["committed"].toBool() != *committed))
        return std::nullopt;
    auto artwork = pinArtwork(*project, assets);
    if (!artwork)
        return std::nullopt;
    return Working{std::move(*project), std::move(*marker), std::move(*artwork)};
}

inline bool matchesWrittenProject(Working const& work, QByteArray const& expected)
{
    auto const& file = work.project.file;
    if (expected.isEmpty() || file.stamp.size > quint64(BoardProjectFolder::maxProjectBytes))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (quint64 at = 0; at < file.stamp.size;) {
        auto const count = std::min<quint64>(512 * 1024, file.stamp.size - at);
        auto const block = Local::read(file.handle, count, at == 0);
        if (quint64(block.size()) != count)
            return false;
        hash.addData(block);
        at += count;
    }
    return hash.result() == expected && file.unchanged();
}

struct Audio {
    QString asset;
    QByteArray content;
    Local::Identity directory;
    Local::Stamp file;
};

struct AudioPin {
    Local::Handle directory;
    Local::Identity id;
    File file;

    bool unchanged() const { return Local::inspect(directory, true).has_value() && file.unchanged(); }
};

inline std::optional<AudioPin> pinAudio(Working const& work, QString const& asset, Audio const* expected = nullptr)
{
    if (!asset.endsWith(u".wav", Qt::CaseInsensitive) || (expected && asset != expected->asset))
        return std::nullopt;
    auto const& project = work.project.parent;
    auto dir = Local::openAt(project.leaf(), QStringLiteral("audio"), true, FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE);
    auto const id = Local::inspect(dir, true);
    if (!id || id->id.volume != project.identity().volume || (expected && id->id != expected->directory))
        return std::nullopt;
    auto wav = fileAt(dir, asset, id->id.volume);
    if (!wav || (expected && wav->stamp != expected->file))
        return std::nullopt;
    return AudioPin{std::move(dir), id->id, std::move(*wav)};
}

struct Proof {
    QString archivePath, workingPath;
    std::vector<Local::Identity> archiveFolders, workingFolders;
    Local::Stamp archive, project, marker, archiveLock, workingLock;
    ArtworkStamp artwork;
    std::optional<Audio> audio;
};

struct Pins {
    Endpoint archive;
    Working work;
    File archiveLock, workingLock;

    bool unchanged() const
    {
        return archive.file.unchanged() && work.project.file.unchanged() && work.marker.unchanged()
            && archiveLock.unchanged() && workingLock.unchanged() && work.artwork.unchanged();
    }

    bool outside(Local::Directory const& output) const
    {
        return std::none_of(output.ids.cbegin(), output.ids.cend(), [&](Local::Identity const& id) {
            return id == archive.parent.identity() || id == work.cacheRoot();
        });
    }

    Proof seal(QString const& archivePath, QString const& workingPath, std::optional<Audio> audio) const
    {
        return {archivePath, workingPath, archive.parent.ids, work.project.parent.ids, archive.file.stamp,
            work.project.file.stamp, work.marker.stamp, archiveLock.stamp, workingLock.stamp, work.artwork.stamps, std::move(audio)};
    }
};

inline std::optional<Pins> pinLocks(Endpoint archive, Working work)
{
    auto const& project = work.project;
    auto packLock = fileAt(archive.parent.leaf(), archive.leaf + QStringLiteral(".lock"), archive.parent.identity().volume, true);
    auto projectLock = fileAt(project.parent.leaf(), project.leaf + QStringLiteral(".lock"), project.parent.identity().volume, true);
    if (!packLock || !projectLock)
        return std::nullopt;
    return Pins{std::move(archive), std::move(work), std::move(*packLock), std::move(*projectLock)};
}

enum class Change { None, SavedWorkingCopy, SavedPack };

inline std::optional<Pins> pin(Proof const& expected, Change change = Change::None, BoardProjectFolder::Published const* published = nullptr)
{
    auto a = endpoint(expected.archivePath, u".ecbz");
    std::optional<bool> committed;
    if (change != Change::None)
        committed = change == Change::SavedPack;
    auto w = working(expected.archivePath, expected.workingPath, published ? published->artwork : expected.artwork.names, committed);
    if (!a || !w || a->parent.ids != expected.archiveFolders || w->project.parent.ids != expected.workingFolders
        || (change != Change::SavedPack && a->file.stamp != expected.archive)
        || (change == Change::None && w->marker.stamp != expected.marker)
        || (published ? !matchesWrittenProject(*w, published->manifest)
                      : (w->project.file.stamp != expected.project || w->artwork.stamps != expected.artwork)))
        return std::nullopt;
    auto held = pinLocks(std::move(*a), std::move(*w));
    if (!held || held->archiveLock.stamp != expected.archiveLock || held->workingLock.stamp != expected.workingLock)
        return std::nullopt;
    return held;
}
} // namespace BoardPackedPicture
