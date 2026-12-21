// Eclipse - ordinary Windows paths opened one component at a time. No dependency is read by pathname.
#pragma once

#include <QByteArray>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <qt_windows.h>
#include <winternl.h>

namespace portable_scene::local {

constexpr qsizetype maxPath = 240;

inline bool ordinaryName(QString const& value)
{
    if (value.isEmpty() || value.size() > 110 || value == u"." || value == u".." || value.endsWith(u'.')
        || value.endsWith(u' ') || value.contains(u'\0'))
        return false;
    for (QChar const c : value)
        if (c.unicode() < 32 || QStringView(u"\\/:*?\"<>|").contains(c))
            return false;
    QString const stem = value.section(u'.', 0, 0).trimmed().toUpper();
    if (stem == u"CON" || stem == u"PRN" || stem == u"AUX" || stem == u"NUL" || stem == u"CLOCK$"
        || stem == u"CONIN$" || stem == u"CONOUT$")
        return false;
    return stem.size() != 4 || !(stem.startsWith(u"COM") || stem.startsWith(u"LPT"))
        || !QStringView(u"123456789\u00B9\u00B2\u00B3").contains(stem.back());
}

struct Path {
    QString drive;
    QStringList parts;
    QString text() const { return drive + parts.join(u'/'); }
};

inline std::optional<Path> absolute(QString const& path)
{
    QString const clean = QDir::fromNativeSeparators(path);
    if (clean.size() < 3 || clean.size() > maxPath || clean[1] != u':' || clean[2] != u'/'
        || clean[0].toUpper() < u'A' || clean[0].toUpper() > u'Z' || clean[0].unicode() > 127)
        return std::nullopt;
    Path result{clean.first(3).toUpper(), clean.size() == 3 ? QStringList() : clean.sliced(3).split(u'/')};
    if (!std::all_of(result.parts.cbegin(), result.parts.cend(), ordinaryName))
        return std::nullopt;
    return result;
}

struct Handle {
    HANDLE ptr = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE held = INVALID_HANDLE_VALUE) : ptr(held) {}
    ~Handle() { close(); }
    Handle(Handle const&) = delete;
    Handle& operator=(Handle const&) = delete;
    Handle(Handle&& other) noexcept : ptr(std::exchange(other.ptr, INVALID_HANDLE_VALUE)) {}
    Handle& operator=(Handle&& other) noexcept
    {
        if (this != &other) {
            close();
            ptr = std::exchange(other.ptr, INVALID_HANDLE_VALUE);
        }
        return *this;
    }
    explicit operator bool() const { return ptr != INVALID_HANDLE_VALUE && ptr != nullptr; }
    void close()
    {
        if (*this)
            CloseHandle(std::exchange(ptr, INVALID_HANDLE_VALUE));
    }
};

struct Identity {
    DWORD volume = 0;
    quint64 index = 0;
    bool operator==(Identity const&) const = default;
};

struct Stamp {
    Identity id;
    quint64 size = 0;
    qint64 changed = 0;
    qint64 written = 0;
    bool operator==(Stamp const&) const = default;
};

inline wchar_t const* wide(QString const& value)
{
    return reinterpret_cast<wchar_t const*>(value.utf16());
}

inline std::optional<Stamp> inspect(Handle const& file, bool directory)
{
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO times{};
    if (!file || GetFileType(file.ptr) != FILE_TYPE_DISK || !GetFileInformationByHandle(file.ptr, &info)
        || !GetFileInformationByHandleEx(file.ptr, FileBasicInfo, &times, sizeof times))
        return std::nullopt;
    constexpr DWORD unsupported = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE
        | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_ENCRYPTED;
    if ((info.dwFileAttributes & unsupported) || bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory
        || (!directory && info.nNumberOfLinks != 1))
        return std::nullopt;
    Identity const id{info.dwVolumeSerialNumber, (quint64(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
    if (!id.index)
        return std::nullopt;
    return Stamp{id, (quint64(info.nFileSizeHigh) << 32) | info.nFileSizeLow, times.ChangeTime.QuadPart, times.LastWriteTime.QuadPart};
}

inline Handle volume(QString const& drive)
{
    QString const win = QDir::toNativeSeparators(drive);
    if (GetDriveTypeW(wide(win)) != DRIVE_FIXED)
        return Handle{};
    wchar_t device[512]{};
    if (!QueryDosDeviceW(wide(drive.first(2)), device, DWORD(std::size(device))))
        return Handle{};
    QString const mapping = QString::fromWCharArray(device);
    if (!mapping.startsWith(u"\\Device\\HarddiskVolume"))
        return Handle{};
    // Opening a component through a mapped/substituted drive or a mounted/reparse ancestor is not allowed.
    auto const tail = QStringView(mapping).sliced(QStringView(u"\\Device\\HarddiskVolume").size());
    if (tail.isEmpty() || !std::all_of(tail.cbegin(), tail.cend(), [](QChar c) { return c >= u'0' && c <= u'9'; }))
        return Handle{};
    Handle handle(CreateFileW(wide(win), FILE_READ_ATTRIBUTES | FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    wchar_t type[32]{};
    if (!inspect(handle, true) || !GetVolumeInformationByHandleW(handle.ptr, nullptr, 0, nullptr, nullptr, nullptr, type, DWORD(std::size(type)))
        || QString::fromWCharArray(type) != u"NTFS")
        return Handle{};
    // Bind to the same physical drive mapping again after opening the handle.
    wchar_t second[512]{};
    if (!QueryDosDeviceW(wide(drive.first(2)), second, DWORD(std::size(second))) || mapping != QString::fromWCharArray(second))
        return Handle{};
    return handle;
}

// A single component, relative to a verified directory handle. Even a rename or a reparse point in an
// ancestor cannot make the kernel follow a different path between validating and opening the leaf.
inline Handle openAt(Handle const& dir, QString const& name, bool directory, ACCESS_MASK access,
                     ULONG share = FILE_SHARE_READ, ULONG disposition = FILE_OPEN, NTSTATUS* result = nullptr)
{
    static auto const open = std::bit_cast<decltype(&NtCreateFile)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCreateFile"));
    if (!dir || !ordinaryName(name) || !open)
        return Handle{};
    HANDLE found = INVALID_HANDLE_VALUE;
    USHORT const length = USHORT(name.size() * sizeof(wchar_t));
    UNICODE_STRING one{length, length, const_cast<wchar_t*>(wide(name))};
    OBJECT_ATTRIBUTES attributes{};
    InitializeObjectAttributes(&attributes, &one, OBJ_CASE_INSENSITIVE, dir.ptr, nullptr);
    IO_STATUS_BLOCK io{};
    NTSTATUS const code = open(&found, access | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attributes, &io, nullptr,
                               FILE_ATTRIBUTE_NORMAL, share, disposition, FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT
                                   | (directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE), nullptr, 0);
    if (result)
        *result = code;
    return Handle(code >= 0 ? found : INVALID_HANDLE_VALUE);
}

struct Directory {
    std::vector<Handle> chain;
    std::vector<Identity> ids;
    Handle const& leaf() const { return chain.back(); }
    Identity identity() const { return ids.back(); }
};

inline std::optional<Directory> directory(Path const& path, ACCESS_MASK leafAccess = FILE_TRAVERSE)
{
    Directory verified;
    auto root = volume(path.drive);
    auto info = inspect(root, true);
    if (!info || (path.parts.isEmpty() && leafAccess != FILE_TRAVERSE))
        return std::nullopt;
    verified.ids.push_back(info->id);
    verified.chain.push_back(std::move(root));
    for (qsizetype i = 0; i < path.parts.size(); ++i) {
        auto next = openAt(verified.leaf(), path.parts[i], true, i + 1 == path.parts.size() ? leafAccess : FILE_TRAVERSE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE);
        info = inspect(next, true);
        if (!info || info->id.volume != verified.ids.front().volume)
            return std::nullopt;
        verified.ids.push_back(info->id);
        verified.chain.push_back(std::move(next));
    }
    return verified;
}

inline Handle fileIn(Directory const& root, QStringList const& relative, bool read, std::vector<Handle>& pinned)
{
    if (relative.isEmpty())
        return Handle{};
    Handle const* dir = &root.leaf();
    for (qsizetype i = 0; i + 1 < relative.size(); ++i) {
        auto sub = openAt(*dir, relative[i], true, FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE);
        auto const info = inspect(sub, true);
        if (!info || info->id.volume != root.identity().volume)
            return Handle{};
        pinned.push_back(std::move(sub));
        dir = &pinned.back();
    }
    return openAt(*dir, relative.last(), false, read ? FILE_READ_DATA : 0);
}

inline QByteArray read(Handle const& file, quint64 size, bool rewind = false)
{
    // The caller checks the aggregate budget before passing a size.
    if (!size || size > quint64(std::numeric_limits<DWORD>::max())
        || (rewind && !SetFilePointerEx(file.ptr, LARGE_INTEGER{}, nullptr, FILE_BEGIN)))
        return {};
    QByteArray bytes(qsizetype(size), Qt::Uninitialized);
    DWORD actual = 0;
    if (!ReadFile(file.ptr, bytes.data(), DWORD(size), &actual, nullptr) || actual != size)
        return {};
    return bytes;
}

inline bool absent(Handle const& dir, QString const& leaf)
{
    // FILE_NON_DIRECTORY_FILE lets an existing directory also fail, but only a genuinely absent NAME permits use.
    NTSTATUS reason = 0;
    auto const existing = openAt(dir, leaf, false, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN, &reason);
    return !existing && quint32(reason) == 0xC0000034u; // STATUS_OBJECT_NAME_NOT_FOUND on this verified parent
}


class Staging {
public:
    explicit Staging(Handle const& parent)
        : m_name(QStringLiteral(".eclipse-portable-") + QUuid::createUuid().toString(QUuid::Id128))
    {
        addChild(parent, m_name, 0, true);
        if (!m_files.empty())
            m_folders.insert(QString(), 0);
    }

    ~Staging() { if (!m_published) discard(); }

    bool isValid() const { return !m_files.empty() && m_files.front().id.index; }
    QString name() const { return m_name; }

    bool addFolderFile(QString const& path, QByteArray const& bytes)
    {
        QStringList const parts = path.split(u'/');
        if (parts.isEmpty() || !std::all_of(parts.cbegin(), parts.cend(), ordinaryName))
            return false;
        QString child;
        size_t dir = 0;
        for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
            if (!child.isEmpty())
                child += u'/';
            child += parts[i];
            auto const at = m_folders.constFind(child);
            if (at != m_folders.cend()) {
                dir = *at;
                continue;
            }
            size_t const next = m_files.size();
            if (!addChild(m_files[dir].held, parts[i], dir, true))
                return false;
            dir = next;
            m_folders.insert(child, dir);
        }
        if (!addChild(m_files[dir].held, parts.last(), dir, false))
            return false;
        DWORD actual = 0;
        return WriteFile(m_files.back().held.ptr, bytes.constData(), DWORD(bytes.size()), &actual, nullptr)
            && actual == bytes.size() && FlushFileBuffers(m_files.back().held.ptr);
    }

    bool publish(Handle const& parent, QString const& name)
    {
        if (!ordinaryName(name) || !complete())
            return false;
        // NTFS will not rename a directory with open child handles. Keep the stage root and the
        // destination parent pinned. Publication is a single native rename with replacement disabled.
        size_t const length = size_t(name.size()) * sizeof(wchar_t);
        size_t const bytes = sizeof(FILE_RENAME_INFO) + length;
        auto held = std::make_unique<std::byte[]>(bytes);
        auto* const info = reinterpret_cast<FILE_RENAME_INFO*>(held.get());
        info->ReplaceIfExists = FALSE;
        info->RootDirectory = parent.ptr;
        info->FileNameLength = DWORD(length);
        std::memcpy(info->FileName, wide(name), length);
        using RenameFile = NTSTATUS (NTAPI*)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);
        static auto const rename = std::bit_cast<RenameFile>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetInformationFile"));
        if (!rename)
            return false;
        constexpr auto renameInformation = FILE_INFORMATION_CLASS(10); // FileRenameInformation
        IO_STATUS_BLOCK result{};
        for (size_t i = m_files.size(); i > 1; --i)
            m_files[i - 1].held.close();
        m_published = rename(m_files.front().held.ptr, &result, info, ULONG(bytes), renameInformation) >= 0;
        return m_published;
    }

    bool discard()
    {
        if (m_published)
            return false;
        // If publication failed after closing child handles, reacquire only exact entries we created,
        // so neither a changed name nor a foreign child can be removed.
        for (size_t i = 1; i < m_files.size(); ++i) {
            Entry& entry = m_files[i];
            if (entry.held)
                continue;
            auto const& parent = m_files[entry.parent].held;
            Handle candidate = openAt(parent, entry.name, entry.directory,
                                      DELETE | (entry.directory ? FILE_TRAVERSE : 0), FILE_SHARE_READ);
            auto const current = inspect(candidate, entry.directory);
            if (current && current->id == entry.id)
                entry.held = std::move(candidate);
        }
        bool clean = true;
        for (auto it = m_files.rbegin(); it != m_files.rend(); ++it) {
            if (!it->held)
                continue;
            FILE_DISPOSITION_INFO remove{TRUE};
            clean = bool(SetFileInformationByHandle(it->held.ptr, FileDispositionInfo, &remove, sizeof remove)) && clean;
            it->held.close();
        }
        m_files.clear();
        return clean;
    }

private:
    Staging(Staging const&) = delete;
    Staging& operator=(Staging const&) = delete;

    static constexpr ACCESS_MASK folderAccess = FILE_TRAVERSE | FILE_LIST_DIRECTORY | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY;
    struct Entry {
        Handle held;
        Identity id;
        QString name;
        size_t parent = 0;
        bool directory = false;
    };

    bool addChild(Handle const& parent, QString const& name, size_t owner, bool directory)
    {
        auto file = openAt(parent, name, directory, DELETE | (directory ? folderAccess : FILE_WRITE_DATA), FILE_SHARE_READ, FILE_CREATE);
        if (!file)
            return false;
        auto const checked = inspect(file, directory);
        m_files.push_back({std::move(file), checked ? checked->id : Identity{}, name, owner, directory});
        return bool(checked);
    }

    bool complete() const
    {
        // Refuse an unexpected or replaced stage entry. Do not decode/open paths seen in the listing.
        for (auto const i : m_folders) {
            QHash<QString, quint64> expected;
            for (size_t n = 1; n < m_files.size(); ++n)
                if (auto const& child = m_files[n]; child.parent == i)
                    expected.insert(child.name, child.id.index);
            alignas(FILE_ID_BOTH_DIR_INFO) std::byte entries[16384];
            FILE_INFO_BY_HANDLE_CLASS mode = FileIdBothDirectoryRestartInfo;
            for (;;) {
                if (!GetFileInformationByHandleEx(m_files[i].held.ptr, mode, entries, sizeof entries)) {
                    if (GetLastError() != ERROR_NO_MORE_FILES || !expected.isEmpty())
                        return false;
                    break;
                }
                for (size_t at = 0;;) {
                    if (at + offsetof(FILE_ID_BOTH_DIR_INFO, FileName) > sizeof entries)
                        return false;
                    auto const& entry = *reinterpret_cast<FILE_ID_BOTH_DIR_INFO const*>(entries + at);
                    if (entry.FileNameLength % sizeof(wchar_t)
                        || at + offsetof(FILE_ID_BOTH_DIR_INFO, FileName) + entry.FileNameLength > sizeof entries)
                        return false;
                    auto const name = QString::fromWCharArray(entry.FileName, qsizetype(entry.FileNameLength / sizeof(wchar_t)));
                    if (name != u"." && name != u"..") {
                        auto const found = expected.constFind(name);
                        if (found == expected.cend() || quint64(entry.FileId.QuadPart) != *found
                            || (entry.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                            return false;
                        expected.remove(name);
                    }
                    if (!entry.NextEntryOffset)
                        break;
                    if (entry.NextEntryOffset < offsetof(FILE_ID_BOTH_DIR_INFO, FileName)
                        || entry.NextEntryOffset % alignof(FILE_ID_BOTH_DIR_INFO))
                        return false;
                    at += entry.NextEntryOffset;
                }
                mode = FileIdBothDirectoryInfo;
            }
        }
        return true;
    }

    QString m_name;
    QHash<QString, size_t> m_folders;
    std::vector<Entry> m_files;
    bool m_published = false;
};

} // namespace portable_scene::local
