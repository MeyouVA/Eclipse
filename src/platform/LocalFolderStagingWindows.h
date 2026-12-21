// Eclipse - tracked same-parent staging for new local folders.
#pragma once

#include "platform/LocalFilesWindows.h"

#include <QByteArrayView>

namespace local_files_windows {

class StagedFolder {
public:
    StagedFolder(Handle const& parent, QString const& prefix)
        : m_name(prefix + QUuid::createUuid().toString(QUuid::Id128))
    {
        addChild(parent, m_name, 0, true);
        if (!m_files.empty())
            m_folders.insert(QString(), 0);
    }

    ~StagedFolder() { if (!m_published) discard(); }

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

    template <typename Producer> bool addRootStream(QString const& name, quint64 size, Producer const& produce)
    {
        if (!isValid() || !ordinaryName(name) || !size || !addChild(m_files.front().held, name, 0, false))
            return false;
        auto const& entry = m_files.back();
        quint64 written = 0;
        auto const append = [&](QByteArrayView bytes) {
            if (quint64(bytes.size()) > size - written || quint64(bytes.size()) > std::numeric_limits<DWORD>::max())
                return false;
            if (bytes.isEmpty())
                return true;
            DWORD actual = 0;
            if (!WriteFile(entry.held.ptr, bytes.data(), DWORD(bytes.size()), &actual, nullptr) || actual != bytes.size())
                return false;
            written += actual;
            return true;
        };
        if (!produce(append) || written != size || !FlushFileBuffers(entry.held.ptr))
            return false;
        auto const checked = inspect(entry.held, false);
        return checked && checked->id == entry.id && checked->size == size;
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
    StagedFolder(StagedFolder const&) = delete;
    StagedFolder& operator=(StagedFolder const&) = delete;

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

} // namespace local_files_windows
