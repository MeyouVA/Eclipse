// Eclipse - build a read-only render plan from the exact numbered scene manifests of a locally selected Storyboard handoff.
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

QString tr(char const* text) { return QCoreApplication::translate("RenderQueueHandoff", text); }

bool containsPath(QString const& root, QString const& path)
{
    QString const parent = comparablePath(root), target = comparablePath(path);
    return target == parent || target.startsWith(parent.endsWith(u'/') ? parent : parent + u'/');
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

void notice(QWidget& parent, QString const& message)
{
    QMessageBox box(QMessageBox::Information, tr("No Handoff Plan"), message, QMessageBox::Ok, &parent);
    box.setObjectName(QStringLiteral("RenderHandoffPlanNotice"));
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

}

void showHandoffPlan(QWidget& parent, QVector<RenderQueue::Job> queued)
{
    QString const origin = QFileDialog::getExistingDirectory(&parent, tr("Choose a Storyboard Animation Handoff Folder"));
    if (origin.isEmpty())
        return;
    Manifest const m = selectedManifest(origin);
    if (m.shots.isEmpty()) {
        notice(parent, tr("Choose an ordinary local folder created by Storyboard’s Scene Range as Animation Projects export, with its handoff.json. Older bundles still open as individual Animation scenes."));
        return;
    }
    QString const selected = QFileDialog::getExistingDirectory(&parent, tr("Choose a Planned Render Output Folder"), QFileInfo(m.folder).absolutePath());
    if (selected.isEmpty())
        return;
    Manifest const current = selectedManifest(origin);
    if (current.folder != m.folder || current.bytes != m.bytes || current.shots.isEmpty()) {
        notice(parent, tr("The handoff folder or manifest changed. Open Handoff Plan again."));
        return;
    }
    QString const parentFolder = ordinaryFolder(selected);
    QString const output = QDir(parentFolder).filePath(QStringLiteral("Handoff Renders %1-%2").arg(Handoff::padded(m.shots.front().ordinal), Handoff::padded(m.shots.back().ordinal)));
    if (parentFolder.isEmpty() || containsPath(m.folder, output)) {
        notice(parent, tr("Choose an ordinary local output folder outside the handoff. No files or jobs were changed."));
        return;
    }
    QVector<RenderQueue::Job> jobs;
    QHash<QString, SceneHeader> headers;
    qint64 remaining = 128 * 1024 * 1024;
    for (Handoff::Shot const& shot : m.shots) {
        QString const scene = ordinaryChildFile(m.folder, Handoff::scenePath(shot.ordinal));
        if (scene.isEmpty()) {
            notice(parent, tr("Scene %1 is missing or is not an ordinary file inside the handoff. Keep the exported scene folders together.").arg(shot.ordinal));
            return;
        }
        SceneHeader const head = readSceneHeader(scene, remaining, true);
        if (!head.issue.isEmpty()) {
            notice(parent, tr("Scene %1 could not be checked: %2").arg(QString::number(shot.ordinal), head.issue));
            return;
        }
        if (head.digest != shot.digest || head.frames != shot.frames) {
            notice(parent, tr("Scene %1 changed after the handoff was exported. Export a fresh handoff to review this plan.").arg(shot.ordinal));
            return;
        }
        headers.insert(scene, head);
        RenderQueue::Job job;
        job.scene = scene;
        job.first = 1;
        job.last = shot.frames;
        job.folder = QDir(output).filePath(Handoff::sceneStem(shot.ordinal));
        jobs.append(job);
    }

    Review review = inspectQueue(jobs, headers);
    for (ReviewRow& row : review.rows) {
        Handoff::Shot const& shot = m.shots[row.queueRow - 1];
        row.sourceRange = tr("%1–%2").arg(shot.boardFirst).arg(shot.boardLast());
        row.notes.prepend(tr("Storyboard scene %1: source frames %2.").arg(QString::number(shot.ordinal), row.sourceRange));
        QString const checkFolder = comparablePath(jobs[row.queueRow - 1].folder);
        for (qsizetype i = 0; i < queued.size(); ++i)
            if (!queued[i].folder.isEmpty() && comparablePath(QDir(queued[i].folder).absolutePath()) == checkFolder)
                row.issues << tr("Existing queue row %1 already uses this proposed output folder.").arg(i + 1);
    }
    showReviewDialog(&parent, jobs, review, tr("Storyboard Handoff Plan"),
                     tr("Proposed PNG jobs only. Nothing is added to Batch Rendering or written to disk."));
}

}
