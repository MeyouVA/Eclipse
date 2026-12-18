#include "board/model/BoardDocument.h"
#include "board/model/BoardArchive.h"
#include "board/model/BoardPackCache.h"
#include "board/model/BoardProjectFolder.h"

#include <QDir>
#include <QFileInfo>
#include <QLockFile>

void BoardDocument::leavePack()
{
    m_packLock.reset();
    m_pack.clear();
}

bool BoardDocument::openPack(QString const& pack, bool keepCache, QString* error)
{
    QFileInfo const info(pack);
    QString const canonical = info.canonicalFilePath();
    if (!BoardPackCache::isPack(pack) || !info.isFile() || info.isSymLink() || canonical.isEmpty()) {
        if (error)
            *error = tr("Choose an existing, regular .ecbz packed project.");
        return false;
    }
    bool const samePack = canonical.compare(m_pack, Qt::CaseInsensitive) == 0;
    auto lock = samePack ? std::move(m_packLock) : lockProject(canonical, error);
    return lock && openPackLocked(canonical, keepCache, std::move(lock), error);
}

bool BoardDocument::openPackLocked(QString const& canonical, bool keepCache, std::unique_ptr<QLockFile> lock, QString* error)
{
    bool const samePack = canonical.compare(m_pack, Qt::CaseInsensitive) == 0;
    auto const cached = BoardPackCache::find(canonical);
    QString projectFile = keepCache ? cached.projectFile : QString();
    if (projectFile.isEmpty()) {
        if (samePack && !cached.projectFile.isEmpty() && cached.projectFile == m_path) {
            m_packLock = std::move(lock);
            if (error)
                *error = tr("Close the packed project before unpacking it again.");
            return false;
        }
        if (!cached.folder.isEmpty() && !BoardPackCache::discard(cached, error))
            return false;
        projectFile = BoardPackCache::unpack(canonical, error);
    }
    if (projectFile.isEmpty() || !open(projectFile, error)) {
        if (samePack)
            m_packLock = std::move(lock);
        return false;
    }
    m_packLock = std::move(lock);
    m_pack = canonical;
    return true;
}

BoardDocument::PackedCopyResult BoardDocument::saveAsPacked(QString const& path, CopyDraft const& draft, QString* error)
{
    auto fail = [error](QString const& message) {
        if (error)
            *error = message;
        return PackedCopyResult::Failed;
    };
    QFileInfo const destination(path);
    QString const folder = destination.absoluteDir().canonicalPath();
    if (m_path.isEmpty() || !BoardPackCache::isPack(path) || folder.isEmpty() || destination.isSymLink())
        return fail(tr("Choose a regular .ecbz file in an existing folder."));
    QString const canonical = QDir(folder).filePath(destination.fileName());
    if (canonical.compare(m_pack, Qt::CaseInsensitive) == 0)
        return fail(tr("Choose a different filename for the packed copy, or Save and then use Save and Pack."));

    auto lock = lockProject(canonical, error);
    if (!lock)
        return PackedCopyResult::Failed;
    if (BoardPackCache::find(canonical).pending())
        return fail(tr("The destination has unpacked changes. Pack those changes first, or choose a different filename."));
    auto const prepared = prepareCopy(draft, error);
    if (!prepared || !BoardArchive::pack(prepared->project, m_path, canonical, error))
        return PackedCopyResult::Failed;

    // Do not close the source first. Only a verified open resets the live document;
    // the destination lock also prevents another editor swapping the archive meanwhile.
    return openPackLocked(canonical, false, std::move(lock), error) ? PackedCopyResult::Opened : PackedCopyResult::Written;
}

bool BoardDocument::commitPackWithDraft(CopyDraft const& draft, QString* detail)
{
    if (detail)
        detail->clear();
    auto const cache = BoardPackCache::forProject(m_path);
    if (m_pack.isEmpty() || !m_packLock || !m_packLock->isLocked() || !m_projectLock || !m_projectLock->isLocked()
        || cache.pack.compare(m_pack, Qt::CaseInsensitive) != 0) {
        if (detail)
            *detail = tr("The original packed project or its working cache is no longer available.");
        return false;
    }
    auto prepared = prepareCopy(draft, detail);
    if (!prepared)
        return false;
    auto const bytes = prepared->project.toBytes(detail);
    if (bytes.isEmpty())
        return false;

    // Keep the old cache manifest and recovery until the archive is published.
    // The cache's save lock covers its staged manifest and both publications.
    bool archiveWritten = false;
    if (!BoardProjectFolder::save(cache.projectFile, bytes, detail, {}, [&] {
            archiveWritten = BoardArchive::pack(prepared->project, cache.projectFile, cache.pack, detail);
            return archiveWritten;
        })) {
        if (archiveWritten && detail)
            *detail = tr("The packed file was updated, but the working cache could not be saved. The Stage draft is still open.\n%1")
                .arg(*detail);
        return false;
    }

    if (!BoardPackCache::setCommitted(cache.projectFile, true) && detail)
        *detail = tr("The packed file and working copy were saved, but the cache could not record that they are in sync.");
    clearRecovery();
    m_legacy = false;
    m_project.view = draft.view;
    if (prepared->artworkStep)
        apply(std::move(*prepared->artworkStep), prepared->artworkLabel);
    if (draft.metadata)
        apply(std::move(prepared->project), prepared->metadataLabel);
    m_undo.setClean();
    return true;
}

bool BoardDocument::isPackCommitted() const
{
    return m_pack.isEmpty() || BoardPackCache::forProject(m_path).committed;
}

bool BoardDocument::commitPack(QString* error)
{
    if (m_pack.isEmpty() || !m_undo.isClean()) {
        if (error)
            *error = tr("Save the packed project before packing it.");
        return false;
    }
    return BoardPackCache::commit(m_project, m_path, error);
}
