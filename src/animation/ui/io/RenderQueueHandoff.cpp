// Eclipse - prepare and stage an inert plan from the exact numbered source manifests of a local Storyboard handoff.
#include "animation/ui/io/RenderQueueHandoff.h"

#include "animation/ui/io/RenderQueueReview.h"
#include "model/scene/AnimationHandoff.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

#include <filesystem>

namespace render_queue {
namespace {
namespace Handoff = animation_handoff;

constexpr qsizetype stagingLimit = 96;
constexpr qsizetype queueCheckLimit = 512;

QString tr(char const* text) { return QCoreApplication::translate("RenderQueueHandoff", text); }

bool containsPath(QString const& root, QString const& path)
{
    QString const parent = comparablePath(root), target = comparablePath(path);
    return target == parent || target.startsWith(parent.endsWith(u'/') ? parent : parent + u'/');
}

bool overlaps(QString const& first, QString const& second)
{
    return containsPath(first, second) || containsPath(second, first);
}

QString ordinaryFolder(QString const& path)
{
    return localLocation(path) == Location::Folder ? QFileInfo(path).canonicalFilePath() : QString();
}

QString ordinaryChildFile(QString const& root, QString const& relative)
{
    QString const path = QDir(root).filePath(relative);
    if (localLocation(path) != Location::File)
        return {};
    QString const exact = QFileInfo(path).canonicalFilePath();
    if (exact.isEmpty() || !containsPath(root, exact) || comparablePath(path) != comparablePath(exact))
        return {};
    std::error_code error;
#ifdef Q_OS_WIN
    std::filesystem::path const native(exact.toStdWString());
#else
    std::filesystem::path const native(exact.toUtf8().constData());
#endif
    auto const links = std::filesystem::hard_link_count(native, error);
    return !error && links == 1 ? exact : QString();
}

// Resolve the ordinary existing ancestor of an unused queue folder too. Don't follow links,
// inspect a network location, or treat an unverifiable queue destination as disjoint.
QString comparableFolder(QString path)
{
    QStringList tail;
    while (true) {
        Location const location = localLocation(path);
        if (location == Location::Folder) {
            QString const existing = ordinaryFolder(path);
            return existing.isEmpty() || tail.isEmpty() ? existing : QDir(existing).filePath(tail.join(u'/'));
        }
        if (location != Location::Missing || tail.size() >= 64)
            return {};
        QFileInfo const info(QDir::cleanPath(QDir::fromNativeSeparators(path)));
        QString const parent = info.absolutePath();
        if (parent == path || info.fileName().isEmpty())
            return {};
        tail.prepend(info.fileName());
        path = parent;
    }
}

struct Manifest {
    QString folder;
    QByteArray bytes;
    QVector<Handoff::Shot> shots;
};

Manifest selectedManifest(QString const& directory)
{
    Manifest m;
    m.folder = ordinaryFolder(directory);
    if (m.folder.isEmpty())
        return m;
    QString const path = ordinaryChildFile(m.folder, QLatin1String(Handoff::manifestFile));
    if (path.isEmpty())
        return m;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > Handoff::maxManifestBytes)
        return m;
    m.bytes = file.read(Handoff::maxManifestBytes + 1);
    if (file.error() == QFileDevice::NoError)
        m.shots = Handoff::decode(m.bytes);
    return m;
}

bool sameManifest(Manifest const& current, Manifest const& original)
{
    return !current.shots.isEmpty() && current.folder == original.folder && current.bytes == original.bytes;
}

struct Proposal {
    QString output;
    QVector<RenderQueue::Job> jobs;
    Review review;
};

QString readProposal(Manifest const& manifest, QString const& destination, Proposal& proposal)
{
    if (destination.isEmpty())
        return tr("Choose an ordinary local output folder outside the handoff. No files or jobs were changed.");
    auto const& shots = manifest.shots;
    proposal.output = QDir(destination).filePath(QStringLiteral("Handoff Renders %1-%2")
        .arg(Handoff::padded(shots.front().ordinal), Handoff::padded(shots.back().ordinal)));
    if (containsPath(manifest.folder, proposal.output))
        return tr("Choose an ordinary local output folder outside the handoff. No files or jobs were changed.");

    QHash<QString, SceneHeader> headers;
    qint64 remaining = 128 * 1024 * 1024;
    for (Handoff::Shot const& shot : shots) {
        QString const scene = ordinaryChildFile(manifest.folder, Handoff::scenePath(shot.ordinal));
        if (scene.isEmpty())
            return tr("Scene %1 is missing or is not an ordinary file inside the handoff. Keep the exported scene folders together.").arg(shot.ordinal);
        SceneHeader const head = readSceneHeader(scene, remaining, true);
        if (!head.issue.isEmpty())
            return tr("Scene %1 could not be checked: %2").arg(QString::number(shot.ordinal), head.issue);
        if (head.digest != shot.digest || head.frames != shot.frames)
            return tr("Scene %1 changed after the handoff was exported. Export a fresh handoff to review this plan.").arg(shot.ordinal);
        headers.insert(scene, head);
        RenderQueue::Job job;
        job.scene = scene;
        job.first = 1;
        job.last = shot.frames;
        job.folder = QDir(proposal.output).filePath(Handoff::sceneStem(shot.ordinal));
        proposal.jobs.append(job);
    }
    proposal.review = inspectQueue(proposal.jobs, headers);
    return {};
}

QString stagingIssue(Manifest const& manifest, Proposal const& proposal, HandoffStaging const& staging,
                     QVector<RenderQueue::Job> const& shown, QVector<RenderQueue::Job> const& saved)
{
    if (stagedShotCount(staging) + manifest.shots.size() > stagingLimit)
        return tr("This window can stage up to %1 scenes. Clear staging to make room for a new plan.").arg(stagingLimit);
    for (auto const& prior : staging) {
        if (comparablePath(prior.sourceRoot) == comparablePath(manifest.folder))
            return tr("This exact handoff folder is already staged.");
        if (overlaps(proposal.output, prior.outputRoot))
            return tr("The proposed output overlaps an existing staged destination. Choose a different output folder.");
        if (overlaps(proposal.output, prior.sourceRoot) || overlaps(prior.outputRoot, manifest.folder))
            return tr("A proposed destination overlaps a staged handoff's source folder. Choose a different output folder.");
    }
    if (localLocation(proposal.output) != Location::Missing)
        return tr("Staging needs a new, unused Handoff Renders folder. Choose a different output folder.");
    if (proposal.review.omitted || proposal.review.rows.size() != manifest.shots.size())
        return tr("Not every scene could be reviewed. The plan cannot be staged.");
    for (auto const& row : proposal.review.rows)
        if (!row.issues.isEmpty() || row.firstFile.isEmpty() || row.lastFile.isEmpty())
            return tr("Resolve the issues in the reviewed plan before staging it.");
    if (shown.size() > queueCheckLimit || saved.size() > queueCheckLimit)
        return tr("The current Batch Rendering queue is too large to check for overlaps.");
    QHash<QString, QString> destinations;
    for (auto const* queue : {&shown, &saved})
        for (qsizetype i = 0; i < queue->size(); ++i) {
            auto const& path = queue->at(i).folder;
            auto it = destinations.constFind(path);
            if (it == destinations.cend())
                it = destinations.insert(path, comparableFolder(path));
            if (it->isEmpty())
                return tr("Output for row %1 of the %2 render queue could not be compared safely.")
                    .arg(QString::number(i + 1), queue == &shown ? tr("open") : tr("saved"));
            if (overlaps(proposal.output, *it))
                return tr("Output for row %1 of the %2 render queue overlaps this plan. Choose a different output folder.")
                    .arg(QString::number(i + 1), queue == &shown ? tr("open") : tr("saved"));
        }
    return {};
}

StagedHandoff stagedCopy(Manifest const& manifest, Proposal const& proposal)
{
    StagedHandoff result{manifest.folder, proposal.output, {}};
    result.shots.reserve(manifest.shots.size());
    for (auto const& row : proposal.review.rows) {
        Handoff::Shot const& s = manifest.shots[row.queueRow - 1];
        result.shots.append({s.ordinal, s.boardFirst, s.boardLast(), row.span.first, row.span.last,
                             row.scene, row.folder, row.firstFile, row.lastFile});
    }
    return result;
}

void notice(QWidget& parent, QString const& message)
{
    QMessageBox box(QMessageBox::Information, tr("No Handoff Plan"), message, QMessageBox::Ok, &parent);
    box.setObjectName(QStringLiteral("RenderHandoffPlanNotice"));
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

}

void showHandoffPlan(RenderQueue& queue, HandoffStaging& staging)
{
    QString const origin = QFileDialog::getExistingDirectory(&queue, tr("Choose a Storyboard Animation Handoff Folder"));
    if (origin.isEmpty())
        return;
    Manifest const m = selectedManifest(origin);
    if (m.shots.isEmpty()) {
        notice(queue, tr("Choose an ordinary local folder created by Storyboard's Scene Range as Animation Projects export, with its handoff.json. Older bundles still open as individual Animation scenes."));
        return;
    }
    QString const selected = QFileDialog::getExistingDirectory(&queue, tr("Choose a Planned Render Output Folder"), QFileInfo(m.folder).absolutePath());
    if (selected.isEmpty())
        return;
    if (!sameManifest(selectedManifest(origin), m)) {
        notice(queue, tr("The handoff folder or manifest changed. Open Handoff Plan again."));
        return;
    }
    QString const destination = ordinaryFolder(selected);
    Proposal plan;
    if (QString const issue = readProposal(m, destination, plan); !issue.isEmpty()) {
        notice(queue, issue);
        return;
    }
    QString const unavailable = stagingIssue(m, plan, staging, queue.jobs(), RenderQueue::load());
    for (ReviewRow& row : plan.review.rows) {
        Handoff::Shot const& shot = m.shots[row.queueRow - 1];
        row.sourceRange = tr("%1–%2").arg(shot.boardFirst).arg(shot.boardLast());
        row.notes.prepend(tr("Storyboard scene %1: source frames %2.").arg(QString::number(shot.ordinal), row.sourceRange));
        QString const checkFolder = comparablePath(plan.jobs[row.queueRow - 1].folder);
        auto const& queued = queue.jobs();
        for (qsizetype i = 0; i < queued.size(); ++i)
            if (!queued[i].folder.isEmpty() && comparablePath(QDir(queued[i].folder).absolutePath()) == checkFolder)
                row.issues << tr("Existing queue row %1 already uses this proposed output folder.").arg(i + 1);
    }
    auto const addAll = [&]() -> QString {
        if (!sameManifest(selectedManifest(origin), m) || ordinaryFolder(selected) != destination)
            return tr("The source or chosen output folder changed. Open Handoff Plan again.");
        Proposal current;
        if (QString const issue = readProposal(m, destination, current); !issue.isEmpty())
            return issue;
        if (current.jobs.size() != plan.jobs.size() || current.output != plan.output)
            return tr("The proposed paths changed. Open Handoff Plan again.");
        for (qsizetype i = 0; i < current.jobs.size(); ++i)
            if (current.jobs[i].scene != plan.jobs[i].scene || current.jobs[i].folder != plan.jobs[i].folder)
                return tr("The proposed paths changed. Open Handoff Plan again.");
        if (!sameManifest(selectedManifest(origin), m) || ordinaryFolder(selected) != destination)
            return tr("The source or chosen output folder changed. Open Handoff Plan again.");
        if (QString const issue = stagingIssue(m, current, staging, queue.jobs(), RenderQueue::load()); !issue.isEmpty())
            return issue;
        staging.append(stagedCopy(m, current));
        return {};
    };
    showReviewDialog(&queue, plan.jobs, plan.review, tr("Storyboard Handoff Plan"),
                     tr("Proposed PNG jobs only. Nothing is added to Batch Rendering or written to disk."),
                     {unavailable, addAll});
}

}
