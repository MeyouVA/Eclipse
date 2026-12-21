// Eclipse - derive an inspectable Batch Rendering plan without rendering or writing to any path.
#include "animation/ui/io/RenderQueueReview.h"

#include "animation/ui/io/RenderQueueInspect.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirListing>
#include <QHash>
#include <QImageWriter>
#include <QRegularExpression>
#include <limits>

namespace render_queue {
namespace {

QString tr(char const* text, char const* comment = nullptr, int n = -1)
{
    return QCoreApplication::translate("RenderQueueReview", text, comment, n);
}

constexpr int rowLimit = 128;
constexpr int directoryLimit = 24000;

struct Target {
    int row = 0;
    QString pattern;
    Location location = Location::NotInspected;
};

struct Existing {
    bool limited = false, unreadable = false;
    QHash<QString, QVector<QPair<int, QString>>> matches;
};

QString patternKey(QString const& stem, QString const& suffix) { return comparablePath(stem + u'.' + suffix); }

Existing existingNames(QString const& path, int& remaining)
{
    Existing names;
    if (!QFileInfo(path).isReadable()) {
        names.unreadable = true;
        return names;
    }
    for (auto const& entry : QDirListing(path, QDirListing::IteratorFlag::IncludeHidden)) {
        if (remaining <= 0) {
            names.limited = true;
            break;
        }
        --remaining;
        QString const name = entry.fileName();
        qsizetype const dot = name.lastIndexOf(u'.'), dash = name.lastIndexOf(u'-', dot);
        if (dash < 0 || dot - dash < 5 || name.size() <= dot + 1)
            continue;
        QString const stem = name.left(dash), suffix = name.mid(dot + 1);
        bool ok = false;
        int const frame = name.mid(dash + 1, dot - dash - 1).toInt(&ok);
        if (ok && frame > 0 && imageName(stem, frame, suffix) == name)
            names.matches[patternKey(stem, suffix)].append({frame, name});
    }
    return names;
}

void diagnoseOutputs(QVector<ReviewRow>& rows, QVector<Target> const& targets)
{
    QHash<QString, QVector<int>> groups;
    QHash<QString, Existing> scans;
    int remaining = directoryLimit;
    for (Target const& target : targets) {
        ReviewRow& row = rows[target.row];
        if (target.location == Location::Folder) {
            auto it = scans.constFind(row.folder);
            if (it == scans.cend())
                it = scans.insert(row.folder, existingNames(row.folder, remaining));
            if (it->limited)
                row.issues << tr("Existing output check reached the directory scan limit.");
            if (it->unreadable)
                row.issues << tr("The output directory could not be listed.");
            auto const names = it->matches.constFind(target.pattern);
            if (names != it->matches.cend()) {
                int count = 0;
                QString example;
                for (auto const& [frame, name] : *names)
                    if (frame >= row.span.first && frame <= row.span.last) {
                        ++count;
                        if (example.isEmpty())
                            example = name;
                    }
                if (count) {
                    row.issues << (it->limited ? tr("At least %n matching output name(s) already exist, including %1.", nullptr, count)
                                               : tr("%n matching output name(s) already exist, including %1.", nullptr, count)).arg(example);
                }
            }
        }
        groups[comparablePath(row.folder) + u'/' + target.pattern].append(target.row);
    }
    for (auto const& samePattern : groups) {
        for (qsizetype i = 0; i < samePattern.size(); ++i) {
            ReviewRow& a = rows[samePattern[i]];
            for (qsizetype j = i + 1; j < samePattern.size(); ++j) {
                ReviewRow& b = rows[samePattern[j]];
                int const first = std::max(a.span.first, b.span.first), last = std::min(a.span.last, b.span.last);
                if (first > last)
                    continue;
                QString const advise = tr("Potential output overlap with queue row %1: frames %2–%3.");
                a.issues << advise.arg(b.queueRow).arg(first).arg(last);
                b.issues << advise.arg(a.queueRow).arg(first).arg(last);
            }
        }
    }
}

}

Review inspectQueue(QVector<RenderQueue::Job> const& jobs, QHash<QString, SceneHeader> const& sceneHeaders)
{
    Review result;
    QVector<int> order = priorityOrder(jobs);
    std::stable_partition(order.begin(), order.end(), [&](int i) { return !alreadyDone(jobs[i]); });
    result.omitted = std::max<qsizetype>(0, order.size() - rowLimit);
    order.resize(std::min<qsizetype>(rowLimit, order.size()));
    qint64 remaining = 128 * 1024 * 1024;
    QHash<QString, SceneHeader> headers = sceneHeaders;
    QHash<QString, Location> locations;
    QVector<Target> targets;
    auto const formats = QImageWriter::supportedImageFormats();
    static QRegularExpression const suffixPattern(QStringLiteral("^[a-zA-Z0-9]+$"));
    static QRegularExpression const argumentPattern(QStringLiteral("%L?[0-9]"));
    int nextRun = 0;
    for (int index : order) {
        RenderQueue::Job const& job = jobs[index];
        ReviewRow& row = result.rows.emplaceBack();
        row.queueRow = index + 1;
        row.scene = job.scene;
        row.folder = QDir(job.folder).absolutePath();
        row.suffix = job.format;
        if (alreadyDone(job)) {
            row.notes << tr("Skipped by Batch Rendering: already Done.");
            continue;
        }
        row.runNumber = ++nextRun;
        auto header = headers.constFind(job.scene);
        if (header == headers.cend())
            header = headers.insert(job.scene, readSceneHeader(job.scene, remaining));
        if (!header->issue.isEmpty()) {
            row.issues << header->issue;
        } else {
            row.sceneFrames = header->frames;
            row.fps = header->fps;
            row.span = effectiveSpan(job, header->frames);
            row.size = effectiveSize(job, header->size);
            if (row.span.first != job.first || (job.last > 0 && row.span.last != job.last))
                row.issues << tr("The requested range will be adjusted to the saved scene.");
            if (row.span.last == std::numeric_limits<int>::max())
                row.issues << tr("The last frame reaches the render counter limit; reduce this range before rendering.");
        }
        bool const plainSuffix = suffixPattern.match(job.format).hasMatch();
        if (!plainSuffix)
            row.issues << tr("Not a plain image suffix; output names were not checked.");
        else if (!formats.contains(job.format.toLower().toLatin1()))
            row.issues << tr("No installed Qt image writer advertises this suffix.");
        auto location = locations.constFind(job.folder);
        if (location == locations.cend())
            location = locations.insert(job.folder, localLocation(job.folder));
        switch (*location) {
        case Location::Folder: break;
        case Location::Missing: row.notes << tr("Output folder does not exist yet; it was not created."); break;
        case Location::File:
        case Location::ParentIsFile: row.issues << tr("A file blocks the output folder path."); break;
        case Location::Unavailable: row.issues << tr("The output folder path could not be read."); break;
        case Location::NotInspected: row.issues << tr("Output path was not inspected (empty, relative, nonlocal, linked or special location)."); break;
        }
        if (row.sceneFrames == 0)
            continue;
        QString const name = stem(job);
        row.firstFile = imageName(name, row.span.first, job.format);
        row.lastFile = imageName(name, row.span.last, job.format);
        bool const unusual = argumentPattern.match(name).hasMatch();
        if (unusual)
            row.issues << tr("This scene name uses legacy percent substitution. Output names are shown, but overlap was not checked.");
        if (plainSuffix && !unusual && (*location == Location::Folder || *location == Location::Missing))
            targets.append({int(result.rows.size() - 1), patternKey(name, job.format), *location});
    }
    diagnoseOutputs(result.rows, targets);
    return result;
}

}
