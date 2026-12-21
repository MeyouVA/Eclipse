#include "board/model/BoardDocument.h"
#include "board/model/BoardArchive.h"
#include "board/model/BoardPackCache.h"
#include "board/model/BoardProjectFolder.h"

#include <QDir>
#include <QFileInfo>
#include <QLockFile>

#ifdef Q_OS_WIN
#include "board/model/BoardPackedPictureSourceWindows.h"
#endif

std::shared_ptr<BoardPackedPicture::Proof const> BoardDocument::packedPictureProof() const
{
    if (!m_packedPicture || m_pack.isEmpty() || m_legacy || !m_packLock || !m_projectLock
        || !m_packLock->isLocked() || !m_projectLock->isLocked()
        || m_packLock->fileName() != m_pack + QStringLiteral(".lock") || m_projectLock->fileName() != m_path + QStringLiteral(".lock"))
        return {};
    return m_packedPicture;
}

std::shared_ptr<BoardPackedPicture::Proof const> BoardDocument::beforePackedPictureWrite() const
{
#ifdef Q_OS_WIN
    auto const proof = packedPictureProof();
    if (proof) {
        auto const held = BoardPackedPicture::pin(*proof);
        if (held && held->unchanged())
            return proof;
    }
#endif
    return {};
}

void BoardDocument::afterPackedPictureWrite(std::shared_ptr<BoardPackedPicture::Proof const> const& proof, bool packed,
                                           BoardProjectFolder::Published const* published)
{
#ifdef Q_OS_WIN
    namespace Picture = BoardPackedPicture;
    if (proof && proof == packedPictureProof()) {
        auto const held = Picture::pin(*proof, packed ? Picture::Change::SavedPack : Picture::Change::SavedWorkingCopy, published);
        if (held && held->unchanged()) {
            auto audio = proof->audio;
            if (audio && !Picture::pinAudio(held->work, audio->asset, &*audio))
                audio.reset();
            m_packedPicture = std::make_shared<Picture::Proof>(held->seal(m_pack, m_path, std::move(audio)));
            return;
        }
    }
#else
    Q_UNUSED(proof);
    Q_UNUSED(packed);
    Q_UNUSED(published);
#endif
    m_packedPicture.reset();
}

void BoardDocument::leavePack()
{
    m_packedPicture.reset();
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
#ifdef Q_OS_WIN
    namespace Picture = BoardPackedPicture;
    std::optional<Picture::Endpoint> packed;
    std::optional<Picture::Working> working;
    BoardArchive::CacheEvidence evidence;
#endif
    if (projectFile.isEmpty()) {
        if (samePack && !cached.projectFile.isEmpty() && cached.projectFile == m_path) {
            m_packLock = std::move(lock);
            if (error)
                *error = tr("Close the packed project before unpacking it again.");
            return false;
        }
        if (!cached.folder.isEmpty() && !BoardPackCache::discard(cached, error))
            return false;
#ifdef Q_OS_WIN
        // The normal fresh unpack is the only point that can prove which archive
        // and bytes created this working folder. Existing recovery caches cannot.
        packed = Picture::endpoint(canonical, u".ecbz");
        projectFile = BoardPackCache::unpack(canonical, error, packed ? &evidence : nullptr);
        if (packed && !projectFile.isEmpty()) {
            working = Picture::working(canonical, projectFile, evidence.project.artwork, true);
            if (working && !Picture::matchesWrittenProject(*working, evidence.project.manifest))
                working.reset();
        }
#else
        projectFile = BoardPackCache::unpack(canonical, error);
#endif
    }
    if (projectFile.isEmpty() || !open(projectFile, error)) {
        if (samePack)
            m_packLock = std::move(lock);
        return false;
    }
    m_packLock = std::move(lock);
    m_pack = canonical;
#ifdef Q_OS_WIN
    if (packed && working && !m_legacy && m_path == projectFile) {
        auto const held = Picture::pinLocks(std::move(*packed), std::move(*working));
        if (held && held->unchanged()) {
            std::optional<Picture::Audio> audio;
            if (!evidence.audio.isEmpty() && m_project.sound.asset == evidence.audioAsset) {
                if (auto const wav = Picture::pinAudio(held->work, evidence.audioAsset))
                    audio = Picture::Audio{evidence.audioAsset, evidence.audio, wav->id, wav->file.stamp};
            }
            m_packedPicture = std::make_shared<Picture::Proof>(held->seal(canonical, projectFile, std::move(audio)));
        }
    }
#endif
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
    auto const pictureProof = beforePackedPictureWrite();
    bool archiveWritten = false;
    BoardProjectFolder::Published published;
    if (!BoardProjectFolder::save(cache.projectFile, bytes, detail, {}, [&] {
            archiveWritten = BoardArchive::pack(prepared->project, cache.projectFile, cache.pack, detail);
            return archiveWritten;
        }, pictureProof ? &published : nullptr)) {
        if (archiveWritten && detail)
            *detail = tr("The packed file was updated, but the working cache could not be saved. The Stage draft is still open.\n%1")
                .arg(*detail);
        return false;
    }

    if (BoardPackCache::setCommitted(cache.projectFile, true))
        afterPackedPictureWrite(pictureProof, true, &published);
    else if (detail)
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
    auto const pictureProof = beforePackedPictureWrite();
    if (!BoardPackCache::commit(m_project, m_path, error))
        return false;
    afterPackedPictureWrite(pictureProof, true);
    return true;
}
