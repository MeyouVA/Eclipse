#include "board/model/BoardDocument.h"
#include "board/model/BoardPackCache.h"
#include "board/model/BoardProjectFolder.h"
#include "board/model/BoardReviewExchange.h"
#include "board/model/BoardReviewNote.h"

#include <QFileInfo>
#include <QLockFile>
#include <QSignalBlocker>
#include <QUndoCommand>
#include <algorithm>
#include <limits>
#include <utility>

namespace {
constexpr unsigned contentChanged = 1;
constexpr unsigned reviewStatusChanged = 2;
constexpr unsigned reviewNoteChanged = 4;
constexpr unsigned reviewCuesChanged = 8;
constexpr unsigned captionBatchChanged = 16;
}

class BoardEdit final : public QUndoCommand {
public:
    BoardEdit(BoardProject& current, unsigned& changes, BoardProject next, QString const& label, quint64 session,
              QString const& missingRelinkSource)
        : QUndoCommand(label), m_current(current), m_changes(changes), m_before(current), m_after(std::move(next)),
          m_session(session), m_missingRelinkSource(missingRelinkSource) {}

    void redo() override { m_current = m_after; m_changes |= contentChanged; }
    void undo() override { m_current = m_before; m_changes |= contentChanged; }
    int id() const override { return m_session == 0 ? -1 : 1; }

    bool mergeWith(QUndoCommand const* other) override
    {
        auto const* edit = dynamic_cast<BoardEdit const*>(other);
        if (!edit || edit->m_session != m_session)
            return false;
        m_after = edit->m_after;
        return true;
    }

    void collectSoundAssets(QSet<QString>& assets, QSet<QString>& missingRelinkSources) const
    {
        assets.insert(m_before.sound.asset);
        assets.insert(m_after.sound.asset);
        if (!m_missingRelinkSource.isEmpty())
            missingRelinkSources.insert(m_missingRelinkSource);
    }

private:
    BoardProject& m_current;
    unsigned& m_changes;
    BoardProject m_before;
    BoardProject m_after;
    quint64 m_session;
    QString m_missingRelinkSource;
};

namespace {
class PanelArtworkEdit final : public QUndoCommand {
public:
    PanelArtworkEdit(BoardProject& board, unsigned& changes, int shot, int panel, QVector<BoardLayer> layers)
        : QUndoCommand(BoardDocument::tr("Replace Panel Artwork")), m_board(board), m_changes(changes),
          m_shot(shot), m_panel(panel), m_before(board.shots[shot].panels[panel].layers), m_after(std::move(layers)) {}

    void redo() override { put(m_after); }
    void undo() override { put(m_before); }

private:
    void put(QVector<BoardLayer> const& layers)
    {
        // The normal stack order restores the panel address before undoing its artwork.
        m_board.shots[m_shot].panels[m_panel].layers = layers;
        m_changes |= contentChanged;
    }

    BoardProject& m_board;
    unsigned& m_changes;
    int m_shot;
    int m_panel;
    QVector<BoardLayer> m_before;
    QVector<BoardLayer> m_after;
};

class PanelCameraMoveEdit final : public QUndoCommand {
public:
    PanelCameraMoveEdit(BoardProject& board, unsigned& changes, int shot, int panel, QVector<BoardCameraKey> keys)
        : QUndoCommand(BoardDocument::tr("Apply Camera Move")), m_board(board), m_changes(changes),
          m_shot(shot), m_panel(panel), m_before(board.shots[shot].panels[panel].camera), m_after(std::move(keys)) {}

    void redo() override { put(m_after); }
    void undo() override { put(m_before); }

private:
    void put(QVector<BoardCameraKey> const& keys)
    {
        // Normal stack order restores this panel's address before undoing or redoing its move.
        m_board.shots[m_shot].panels[m_panel].camera = keys;
        m_changes |= contentChanged;
    }

    BoardProject& m_board;
    unsigned& m_changes;
    int m_shot;
    int m_panel;
    QVector<BoardCameraKey> m_before, m_after;
};

class ReviewStatusEdit final : public QUndoCommand {
public:
    using Status = BoardPanel::ReviewStatus;
    ReviewStatusEdit(BoardProject& board, unsigned& changes, int scene, int panel, Status before, Status after)
        : QUndoCommand(BoardDocument::tr("Change Panel Review Status")), m_board(board), m_changes(changes),
          m_scene(scene), m_panel(panel), m_before(before), m_after(after) {}

    void redo() override { put(m_before, m_after); }
    void undo() override { put(m_after, m_before); }

private:
    void put(Status expected, Status value)
    {
        // Content edits are undone in the same stack before this address is reused.
        // Do not replace the board snapshot, its view, or the artwork at this address.
        m_changes |= reviewStatusChanged;
        if (m_scene < 0 || m_scene >= m_board.shots.size())
            return;
        auto& panels = m_board.shots[m_scene].panels;
        if (m_panel >= 0 && m_panel < panels.size() && panels[m_panel].reviewStatus == expected)
            panels[m_panel].reviewStatus = value;
    }

    BoardProject& m_board;
    unsigned& m_changes;
    int m_scene, m_panel;
    Status m_before, m_after;
};

class ReviewNoteEdit final : public QUndoCommand {
public:
    ReviewNoteEdit(BoardProject& board, unsigned& changes, int scene, int panel, QString before, QString after)
        : QUndoCommand(BoardDocument::tr("Change Panel Review Note")), m_board(board), m_changes(changes),
          m_scene(scene), m_panel(panel), m_before(std::move(before)), m_after(std::move(after)) {}

    void redo() override { put(m_before, m_after); }
    void undo() override { put(m_after, m_before); }

private:
    void put(QString const& expected, QString const& value)
    {
        // Ordinary edits restore panel addresses first in this same stack.
        // A note must not restore a whole project or rebuild an active editor.
        m_changes |= reviewNoteChanged;
        if (m_scene < 0 || m_scene >= m_board.shots.size())
            return;
        auto& panels = m_board.shots[m_scene].panels;
        if (m_panel >= 0 && m_panel < panels.size() && panels[m_panel].reviewNote == expected)
            panels[m_panel].reviewNote = value;
    }

    BoardProject& m_board;
    unsigned& m_changes;
    int m_scene, m_panel;
    QString m_before, m_after;
};

class ReviewCuesEdit final : public QUndoCommand {
public:
    ReviewCuesEdit(BoardProject& board, unsigned& changes, int scene, int panel,
                   QVector<BoardReviewCue> before, QVector<BoardReviewCue> after)
        : QUndoCommand(BoardDocument::tr("Change Panel Frame Cues")), m_board(board), m_changes(changes),
          m_scene(scene), m_panel(panel), m_before(std::move(before)), m_after(std::move(after)) {}

    void redo() override { put(m_before, m_after); }
    void undo() override { put(m_after, m_before); }

private:
    void put(QVector<BoardReviewCue> const& expected, QVector<BoardReviewCue> const& value)
    {
        // Structural edits in this same history restore the exact panel address before this step.
        m_changes |= reviewCuesChanged;
        if (m_scene < 0 || m_scene >= m_board.shots.size())
            return;
        auto& panels = m_board.shots[m_scene].panels;
        if (m_panel >= 0 && m_panel < panels.size() && panels[m_panel].reviewCues == expected)
            panels[m_panel].reviewCues = value;
    }

    BoardProject& m_board;
    unsigned& m_changes;
    int m_scene, m_panel;
    QVector<BoardReviewCue> m_before, m_after;
};

struct CaptionPanelChange {
    int shot, panel;
    QVector<Storyboard::Caption> before, after;
};

class CaptionBatchEdit final : public QUndoCommand {
public:
    CaptionBatchEdit(BoardProject& project, unsigned& changes, QVector<CaptionPanelChange> panels)
        : QUndoCommand(BoardDocument::tr("Replace Selected Captions")), m_project(project), m_changes(changes),
          m_panels(std::move(panels)) {}

    void redo() override { put(true); }
    void undo() override { put(false); }

private:
    void put(bool replacing)
    {
        // In the same history stack structural changes are reverted before these addresses are reused.
        auto const& current = std::as_const(m_project);
        for (auto const& edit : m_panels) {
            if (edit.shot < 0 || edit.shot >= current.shots.size() || edit.panel < 0
                || edit.panel >= current.shots[edit.shot].panels.size()
                || current.shots[edit.shot].panels[edit.panel].captions != (replacing ? edit.before : edit.after))
                return;
        }
        for (auto const& edit : m_panels)
            m_project.shots[edit.shot].panels[edit.panel].captions = replacing ? edit.after : edit.before;
        m_changes |= captionBatchChanged;
    }

    BoardProject& m_project;
    unsigned& m_changes;
    QVector<CaptionPanelChange> m_panels;
};

struct ExchangeChange {
    int scene, panel;
    QString beforeId, afterId;
    BoardPanel::ReviewStatus beforeMark, afterMark;
};

class ReviewExchangeEdit final : public QUndoCommand {
public:
    ReviewExchangeEdit(BoardProject& project, unsigned& changes, QString after, QVector<ExchangeChange> rows, QString const& label)
        : QUndoCommand(label), m_project(project), m_changes(changes), m_before(project.reviewExchangeId),
          m_after(std::move(after)), m_rows(std::move(rows)) {}

    void redo() override { put(true); }
    void undo() override { put(false); }

private:
    void put(bool forward)
    {
        // The same history stack restores any intervening structural edits before these addresses are reused.
        // Check the complete batch first. Never restore a project snapshot or refresh Stage/Timeline for review metadata.
        m_changes |= reviewStatusChanged;
        auto const& current = std::as_const(m_project);
        if (current.reviewExchangeId != (forward ? m_before : m_after))
            return;
        for (auto const& row : m_rows) {
            if (row.scene < 0 || row.scene >= current.shots.size() || row.panel < 0
                || row.panel >= current.shots[row.scene].panels.size())
                return;
            auto const& panel = current.shots[row.scene].panels[row.panel];
            if (panel.reviewExchangeId != (forward ? row.beforeId : row.afterId)
                || panel.reviewStatus != (forward ? row.beforeMark : row.afterMark))
                return;
        }
        m_project.reviewExchangeId = forward ? m_after : m_before;
        for (auto const& row : m_rows) {
            auto& panel = m_project.shots[row.scene].panels[row.panel];
            panel.reviewExchangeId = forward ? row.afterId : row.beforeId;
            panel.reviewStatus = forward ? row.afterMark : row.beforeMark;
        }
    }

    BoardProject& m_project;
    unsigned& m_changes;
    QString m_before, m_after;
    QVector<ExchangeChange> m_rows;
};
}

BoardDocument::BoardDocument(QObject* parent) : QObject(parent)
{
    m_undo.setUndoLimit(100);
    connect(&m_undo, &QUndoStack::indexChanged, this, [this] {
        ++m_captionReplaceRevision;
        // An ordinary content refresh already includes each individual metadata view.
        unsigned const changes = std::exchange(m_historyChanges, 0u);
        if (!changes || (changes & contentChanged))
            emit projectChanged();
        else {
            if (changes & reviewStatusChanged)
                emit panelReviewStatusChanged();
            if (changes & reviewNoteChanged)
                emit panelReviewNoteChanged();
            if (changes & reviewCuesChanged)
                emit panelReviewCuesChanged();
            if (changes & captionBatchChanged)
                emit panelCaptionBatchChanged();
        }
    });
    connect(&m_undo, &QUndoStack::cleanChanged, this, [this](bool clean) {
        if (clean && m_wroteRecovery)
            clearRecovery();
    });
}

BoardDocument::~BoardDocument()
{
    disconnect(&m_undo, nullptr, this, nullptr);
}

bool BoardDocument::open(QString const& path, QString* error)
{
    QFileInfo const info(path);
    if (!info.isFile() || info.isSymLink()) {
        if (error)
            *error = tr("Choose an existing, regular project file.");
        return false;
    }
    QString const canonical = info.canonicalFilePath();
    if (canonical.isEmpty()) {
        if (error)
            *error = tr("Could not resolve the project file location.");
        return false;
    }
    bool const sameProject = canonical == m_path;
    auto lock = sameProject ? nullptr : lockProject(canonical, error);
    if (!sameProject && !lock)
        return false;
    BoardProject project;
    bool legacy = false;
    if (!BoardProject::open(canonical, project, error, &legacy))
        return false;
    if (!m_undo.isClean())
        clearRecovery();
    if (!sameProject) {
        leavePack();
        m_projectLock = std::move(lock);
    }
    resetProject(std::move(project), canonical, legacy);
    return true;
}

void BoardDocument::close()
{
    if (!m_undo.isClean())
        clearRecovery();
    m_projectLock.reset();
    leavePack();
    resetProject({}, {});
}

void BoardDocument::resetProject(BoardProject project, QString path, bool legacy)
{
    m_packedPicture.reset();
    ++m_captionReplaceRevision;
    emit projectAboutToReset();
    {
        QSignalBlocker const block(&m_undo);
        m_undo.clear();
        m_historyChanges = 0;
    }
    m_project = std::move(project);
    m_path = std::move(path);
    m_legacy = legacy;
    m_wroteRecovery = false;
    emit projectChanged();
}

bool BoardDocument::save(QString* error)
{
    if (m_path.isEmpty()) {
        if (error)
            *error = tr("Open or create a project before saving.");
        return false;
    }
    auto const pictureProof = beforePackedPictureWrite();
    BoardProjectFolder::Published published;
    if (pictureProof) {
        auto const bytes = m_project.toBytes(error);
        if (bytes.isEmpty() || !BoardProjectFolder::save(m_path, bytes, error, {}, {}, &published))
            return false;
    } else if (!m_project.save(m_path, error)) {
        return false;
    }
    m_legacy = false;
    clearRecovery();
    m_undo.setClean();
    if (!m_pack.isEmpty()) {
        if (BoardPackCache::setCommitted(m_path, false))
            afterPackedPictureWrite(pictureProof, false, &published);
    }
    return true;
}

QSet<QString> BoardDocument::soundAssets(QSet<QString>& missingRelinkSources) const
{
    QSet<QString> assets{m_project.sound.asset};
    for (int i = 0; i < m_undo.count(); ++i)
        if (auto const* command = dynamic_cast<BoardEdit const*>(m_undo.command(i)))
            command->collectSoundAssets(assets, missingRelinkSources);
    assets.remove(QString());
    return assets;
}

bool BoardDocument::hasPanel(int shot, int panel) const
{
    return shot >= 0 && shot < m_project.shots.size() && panel >= 0 && panel < m_project.shots[shot].panels.size();
}

BoardPanel const* BoardDocument::panel(int shot, int panel) const
{
    return hasPanel(shot, panel) ? &m_project.shots[shot].panels[panel] : nullptr;
}

bool BoardDocument::hasLayer(int shot, int panel, int layer) const
{
    return hasPanel(shot, panel) && layer >= 0 && layer < m_project.shots[shot].panels[panel].layers.size();
}

bool BoardDocument::fitsFrames(int frames, int replacing) const
{
    return frames >= 1 && frames <= 1000000 && canGrow(0, frames - replacing);
}

bool BoardDocument::appendPanelAllowed(int frames) const
{
    return frames >= 1 && frames <= 1000000 && canGrow(1, frames);
}

bool BoardDocument::canGrow(qsizetype panels, qint64 frames) const
{
    for (auto const& shot : m_project.shots) {
        panels += shot.panels.size();
        for (auto const& panel : shot.panels)
            frames += panel.length;
    }
    return panels <= 50000 && frames <= std::numeric_limits<int>::max();
}

void BoardDocument::apply(BoardProject project, QString const& label, quint64 session, QString const& missingRelinkSource)
{
    m_undo.push(new BoardEdit(m_project, m_historyChanges, std::move(project), label, session, missingRelinkSource));
}

void BoardDocument::applyPanelArtwork(int shot, int panel, QVector<BoardLayer> layers)
{
    m_undo.push(new PanelArtworkEdit(m_project, m_historyChanges, shot, panel, std::move(layers)));
}

bool BoardDocument::applyCameraMove(int shot, int panel, BoardCameraMove const& move)
{
    if (!cameraMoveBlock(shot, panel, move).isEmpty())
        return false;
    m_undo.push(new PanelCameraMoveEdit(m_project, m_historyChanges, shot, panel, move.keys));
    return true;
}

bool BoardDocument::nextHistoryChangesCameraMove(bool redo) const
{
    int const step = redo ? m_undo.index() : m_undo.index() - 1;
    return step >= 0 && step < m_undo.count() && dynamic_cast<PanelCameraMoveEdit const*>(m_undo.command(step));
}

bool BoardDocument::nextHistoryReplacesPanelArtwork(bool redo) const
{
    int const step = redo ? m_undo.index() : m_undo.index() - 1;
    return step >= 0 && step < m_undo.count() && dynamic_cast<PanelArtworkEdit const*>(m_undo.command(step));
}

bool BoardDocument::captionReplacementWritable() const
{
    return !m_path.isEmpty() && m_projectLock && m_projectLock->isLocked()
        && (m_pack.isEmpty() || (m_packLock && m_packLock->isLocked()));
}

bool BoardDocument::captionReplacePreviewCurrent(CaptionReplacePreview const& preview) const
{
    return preview.m_issue.isEmpty() && preview.m_owner == this && preview.m_revision == m_captionReplaceRevision
        && preview.m_path == m_path && preview.m_pack == m_pack && captionReplacementWritable();
}

bool BoardDocument::applyCaptionReplacements(CaptionReplacePreview const& preview, QVector<int> checkedRows, QString* error)
{
    if (error)
        error->clear();
    auto fail = [error](QString const& message) {
        if (error)
            *error = message;
        return false;
    };
    if (!captionReplacePreviewCurrent(preview))
        return fail(tr("The storyboard changed. Open a fresh replacement preview."));
    if (checkedRows.isEmpty() || checkedRows.size() > preview.m_rows.size())
        return fail(tr("Check the caption fields you want to replace."));
    std::sort(checkedRows.begin(), checkedRows.end());
    if (checkedRows.first() < 0 || checkedRows.last() >= preview.m_rows.size()
        || std::adjacent_find(checkedRows.cbegin(), checkedRows.cend()) != checkedRows.cend())
        return fail(tr("The checked caption fields are no longer valid."));

    QVector<CaptionPanelChange> panels;
    for (int const index : std::as_const(checkedRows)) {
        auto const& row = preview.m_rows[index];
        if (panels.isEmpty() || panels.last().shot != row.shot || panels.last().panel != row.panel) {
            auto const* target = panel(row.shot, row.panel);
            if (!target)
                return fail(tr("A reviewed panel is no longer available."));
            panels.push_back({row.shot, row.panel, target->captions, target->captions});
        }
        auto& captions = panels.last().after;
        auto const cell = std::find_if(captions.begin(), captions.end(), [&](Storyboard::Caption const& caption) {
            return caption.field == row.field && caption.text == row.before;
        });
        if (cell == captions.end())
            return fail(tr("A checked caption changed. Open a fresh replacement preview."));
        if (row.after.isEmpty())
            captions.erase(cell);
        else
            cell->text = row.after;
    }

    // Validate the same native save limits as Replace All, without saving or touching the artwork or sidecars.
    auto staged = m_project;
    for (auto const& edit : std::as_const(panels))
        staged.shots[edit.shot].panels[edit.panel].captions = edit.after;
    if (staged.toBytes(error).isEmpty())
        return false;
    m_undo.push(new CaptionBatchEdit(m_project, m_historyChanges, std::move(panels)));
    return true;
}

bool BoardDocument::nextHistoryChangesCaptionBatch(bool redo) const
{
    int const step = redo ? m_undo.index() : m_undo.index() - 1;
    return step >= 0 && step < m_undo.count() && dynamic_cast<CaptionBatchEdit const*>(m_undo.command(step));
}

bool BoardDocument::setPanelReviewStatus(int scene, int panel, BoardPanel::ReviewStatus expected, BoardPanel::ReviewStatus status)
{
    using Status = BoardPanel::ReviewStatus;
    if (status != Status::NotMarked && status != Status::NeedsRevision && status != Status::ReadyForReview && status != Status::Approved)
        return false;
    auto const* panelAtAddress = this->panel(scene, panel);
    if (m_path.isEmpty() || !panelAtAddress || panelAtAddress->reviewStatus != expected || status == expected)
        return false;
    m_undo.push(new ReviewStatusEdit(m_project, m_historyChanges, scene, panel, expected, status));
    return true;
}

bool BoardDocument::setPanelReviewNote(int scene, int panel, QString const& expected, QString const& text, QString* error)
{
    auto const fail = [error](QString const& reason) {
        if (error)
            *error = reason;
        return false;
    };
    auto const* target = this->panel(scene, panel);
    if (m_path.isEmpty() || !target || target->reviewNote != expected)
        return fail(tr("This panel changed. Open its review note again."));
    auto note = BoardReviewNote::fromText(text, error);
    if (!note || *note == expected)
        return false;
    qsizetype units = note->size() - expected.size();
    for (auto const& shot : std::as_const(m_project.shots))
        for (auto const& item : shot.panels) {
            units += item.reviewNote.size();
            if (units > BoardReviewNote::maxBoardUnits)
                return fail(tr("This storyboard's review notes are full. Shorten or remove another note first."));
        }
    m_undo.push(new ReviewNoteEdit(m_project, m_historyChanges, scene, panel, expected, std::move(*note)));
    return true;
}

bool BoardDocument::setPanelReviewCues(int scene, int panel, QVector<BoardReviewCue> const& expected,
                                      QVector<BoardReviewCue> const& cues, QString* error)
{
    if (error)
        error->clear();
    auto const fail = [error](QString const& reason) {
        if (error)
            *error = reason;
        return false;
    };
    auto const* target = this->panel(scene, panel);
    if (m_path.isEmpty() || !target || target->reviewCues != expected)
        return fail(tr("This panel changed. Open its frame cues again."));
    auto normalized = BoardReviewCues::canonical(cues, error);
    if (!normalized || *normalized == expected)
        return false;
    for (auto const& cue : *normalized)
        if (cue.frame > target->length && std::none_of(expected.cbegin(), expected.cend(),
                [&cue](BoardReviewCue const& existing) { return existing.frame == cue.frame; }))
            return fail(tr("New cues must be placed within the panel's current hold."));

    BoardReviewCues::Budget budget;
    auto const& shots = std::as_const(m_project).shots;
    for (int s = 0; s < shots.size(); ++s)
        for (int p = 0; p < shots[s].panels.size(); ++p)
            if (!budget.add(s == scene && p == panel ? *normalized : shots[s].panels[p].reviewCues))
                return fail(tr("This storyboard's private frame cues are full. Remove or shorten another cue first."));
    m_undo.push(new ReviewCuesEdit(m_project, m_historyChanges, scene, panel, expected, std::move(*normalized)));
    return true;
}

void BoardDocument::renewPanelReviewIdentity(BoardPanel& panel) const
{
    panel.reviewExchangeId = BoardReviewExchange::validId(m_project.reviewExchangeId) ? BoardReviewExchange::newId() : QString();
}

bool BoardDocument::setUpReviewExchange(QString* error)
{
    if (error)
        error->clear();
    auto fail = [error](QString const& reason) { if (error) *error = reason; return false; };
    if (m_path.isEmpty())
        return fail(tr("Open a saved storyboard before setting up the review cut."));
    if (BoardReviewExchange::hasIdentities(m_project))
        return fail(tr("This board already has review identities. They were not replaced."));
    if (QString const issue = BoardReviewExchange::setupProblem(m_project); !issue.isEmpty())
        return fail(issue);
    QVector<ExchangeChange> rows;
    for (int s = 0; s < m_project.shots.size(); ++s) {
        auto const& scene = m_project.shots[s];
        for (int p = 0; p < scene.panels.size(); ++p) {
            auto const& panel = scene.panels[p];
            rows.append({s, p, panel.reviewExchangeId, BoardReviewExchange::newId(), panel.reviewStatus, panel.reviewStatus});
        }
    }
    m_undo.push(new ReviewExchangeEdit(m_project, m_historyChanges, BoardReviewExchange::newId(), std::move(rows), tr("Set Up Review Cut")));
    return true;
}

bool BoardDocument::applyReviewExchange(BoardReviewExchange::Packet const& packet, BoardReviewExchange::Preview const& reviewed, QString* error)
{
    if (error)
        error->clear();
    auto fail = [error](QString const& reason) { if (error) *error = reason; return false; };
    if (m_path.isEmpty())
        return fail(tr("The storyboard is no longer open."));
    auto const current = BoardReviewExchange::inspect(m_project, packet);
    if (!current.issue.isEmpty())
        return fail(current.issue);
    if (current != reviewed)
        return fail(tr("The local review marks changed. Open the import again to see what would be applied."));
    QVector<ExchangeChange> rows;
    for (auto const& row : current.rows)
        if (row.action == BoardReviewExchange::Row::Action::Apply)
            rows.append({row.scene, row.panel, row.panelId, row.panelId, row.current, row.proposed});
    if (rows.isEmpty())
        return fail(tr("There are no eligible unmarked panels. Nothing was changed."));
    m_undo.push(new ReviewExchangeEdit(m_project, m_historyChanges, m_project.reviewExchangeId, std::move(rows), tr("Import Review Marks")));
    return true;
}

bool BoardDocument::setTitles(QString const& title, QString const& subtitle)
{
    if (m_path.isEmpty() || title.size() > 4096 || subtitle.size() > 4096
        || (title == m_project.title && subtitle == m_project.subtitle))
        return false;
    auto next = m_project;
    next.title = title;
    next.subtitle = subtitle;
    apply(std::move(next), tr("Edit Project Titles"));
    return true;
}

bool BoardDocument::setDetails(QString const& episode, QString const& copyright, int startFrame)
{
    if (m_path.isEmpty() || episode.size() > 4096 || copyright.size() > 4096 || startFrame < 0
        || startFrame > BoardProject::maxStartFrame
        || (episode == m_project.episode && copyright == m_project.copyright && startFrame == m_project.startFrame))
        return false;
    auto next = m_project;
    next.episode = episode;
    next.copyright = copyright;
    next.startFrame = startFrame;
    apply(std::move(next), tr("Edit Project Details"));
    return true;
}

bool BoardDocument::canAddShot(QString const& name, int frames) const
{
    return !m_path.isEmpty() && !name.trimmed().isEmpty() && appendPanelAllowed(frames);
}

bool BoardDocument::addShot(QString const& name, int frames, int after)
{
    if (!canAddShot(name, frames))
        return false;
    auto next = m_project;
    int const index = after < 0 ? int(next.shots.size()) : std::min(after, int(next.shots.size()) - 1) + 1;
    auto panel = BoardProject::blankPanel(frames);
    renewPanelReviewIdentity(panel);
    next.shots.insert(index, {uniqueShotName(name.trimmed()), {}, {}, {std::move(panel)}});
    apply(std::move(next), tr("Add Scene"));
    return true;
}

bool BoardDocument::removeShot(int shot)
{
    if (m_project.shots.size() <= 1 || shot < 0 || shot >= m_project.shots.size())
        return false;
    auto next = m_project;
    next.shots.removeAt(shot);
    apply(std::move(next), tr("Remove Scene"));
    return true;
}

bool BoardDocument::canAddPanel(int shot, int frames) const
{
    return shot >= 0 && shot < m_project.shots.size() && appendPanelAllowed(frames);
}

bool BoardDocument::addPanel(int shot, int frames, int after)
{
    if (!canAddPanel(shot, frames))
        return false;
    auto next = m_project;
    auto& panels = next.shots[shot].panels;
    int const index = after < 0 ? int(panels.size()) : std::min(after, int(panels.size()) - 1) + 1;
    auto item = BoardProject::blankPanel(frames);
    renewPanelReviewIdentity(item);
    panels.insert(index, std::move(item));
    apply(std::move(next), tr("Add Panel"));
    return true;
}

bool BoardDocument::removePanel(int shot, int panel)
{
    if (!hasPanel(shot, panel) || m_project.shots[shot].panels.size() <= 1)
        return false;
    auto next = m_project;
    next.shots[shot].panels.removeAt(panel);
    apply(std::move(next), tr("Remove Panel"));
    return true;
}

bool BoardDocument::canSetPanelLength(int shot, int panel, int frames) const
{
    auto const* current = this->panel(shot, panel);
    return current && frames != current->length && fitsFrames(frames, current->length);
}

bool BoardDocument::setPanelLength(int shot, int panel, int frames)
{
    if (!canSetPanelLength(shot, panel, frames))
        return false;
    int const previous = m_project.shots[shot].panels[panel].length;
    auto next = m_project;
    auto& edited = next.shots[shot].panels[panel];
    if (frames < previous)
        edited.camera = BoardCamera::slice(edited.camera, 0, frames);
    edited.length = frames;
    apply(std::move(next), tr("Change Panel Duration"));
    return true;
}
