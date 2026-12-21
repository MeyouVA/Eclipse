#include "board/ui/export/BoardExport.h"
#include "board/ui/export/BoardAnimationSceneWriter.h"
#include "board/ui/export/BoardExportFiles.h"
#include "board/model/BoardDocument.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardFrameNumbers.h"
#include "model/scene/Scene.h"
#include "model/scene/SceneProject.h"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>
#include <algorithm>
#include <tuple>

namespace {
using Track = std::tuple<int, QString, BoardLayer::Kind, bool, bool>;

Track trackFor(BoardLayer const& layer, int row)
{
    return {-row, layer.name, layer.kind, layer.visible, layer.locked};
}

QString tr(char const* message) { return QCoreApplication::translate("BoardExport", message); }

bool addCamera(Scene& scene, BoardProject const& project, QVector<BoardSpan> const& spans)
{
    if (std::none_of(spans.cbegin(), spans.cend(), [&](BoardSpan const& span) {
            return !project.shots[span.shot].panels[span.panel].camera.isEmpty();
        }))
        return true;
    Layer& lens = scene.layers[scene.addLayer(QStringLiteral("Camera"), -1, Layer::Camera)];
    scene.activeCamera = lens.id;
    for (auto const& span : spans) {
        auto const& keys = project.shots[span.shot].panels[span.panel].camera;
        int previous = -1;
        auto push = [&](int local) {
            if (previous == local)
                return true;
            if (lens.keys.size() >= 200000)
                return false;
            Keyframe key;
            key.frame = span.start + local;
            key.pose = boardCameraLayerPose(BoardCamera::poseAt(keys, local));
            key.tween = local < span.length - 1;
            lens.keys.append(std::move(key));
            previous = local;
            return true;
        };
        if (!push(0))
            return false;
        for (qsizetype i = 0; i < keys.size(); ++i) {
            if (i > 0 && keys[i - 1].pose.zoom != keys[i].pose.zoom)
                for (int at = keys[i - 1].frame + 1; at < keys[i].frame; ++at)
                    if (!push(at))
                        return false;
            if (!push(keys[i].frame))
                return false;
        }
        if (!push(span.length - 1))
            return false;
    }
    return true;
}

bool writeAnimation(BoardProject const& project, QString const& projectFile, QString const& folder,
                    bool requireLocalSound, QString* error)
{
    using BoardExport::fail;
    auto const spans = project.spans();
    if (spans.isEmpty())
        return fail(error, tr("The board has no panels."));
    QMap<Track, int> tracks;
    for (auto const& span : spans) {
        auto const& layers = project.shots[span.shot].panels[span.panel].layers;
        for (int l = 0; l < layers.size(); ++l)
            tracks.insert(trackFor(layers[l], l), -1);
    }
    int const frames = spans.last().start + spans.last().length;
    if (frames > 1000000 || qint64(frames) * (tracks.size() + 2) > 20000000)
        return fail(error, tr("The board has too many exposures for one Animation scene."));
    Scene scene;
    scene.layers.clear();
    scene.width = project.width;
    scene.height = project.height;
    scene.fps = project.fps;
    scene.background = QColor(238, 238, 238);
    scene.setFrameCount(frames);
    scene.storyboard = project.timeline();
    for (auto it = tracks.begin(); it != tracks.end(); ++it) {
        auto const& [row, name, kind, visible, locked] = it.key();
        it.value() = scene.addLayer(name);
        auto& layer = scene.layers[it.value()];
        layer.bitmap = kind == BoardLayer::Kind::Bitmap;
        if (layer.bitmap)
            layer.bitmapArt = (1 << Drawing::SheetCount) - 1;
        layer.visible = visible;
        layer.locked = locked;
    }
    for (auto const& span : spans) {
        auto const& layers = project.shots[span.shot].panels[span.panel].layers;
        for (int l = 0; l < layers.size(); ++l) {
            auto& track = scene.layers[tracks.value(trackFor(layers[l], l))];
            int const drawing = int(track.drawings.size());
            track.drawings.append(layers[l].drawing);
            std::fill_n(track.cells.begin() + span.start, span.length, drawing);
        }
    }
    if (!addCamera(scene, project, spans))
        return fail(error, tr("The board has too many camera keys for one Animation scene."));
    if (!project.sound.asset.isEmpty()) {
        QString const path = project.audioPath(projectFile);
        if (!QFileInfo(path).isFile())
            return fail(error, tr("The sound file is missing: %1").arg(project.sound.name));
        auto& sound = scene.layers[scene.addLayer(project.sound.name, -1, Layer::Sound)];
        sound.visible = !project.sound.muted;
        SoundClip clip;
        clip.file = path;
        clip.start = project.sound.start;
        clip.stop = project.sound.start + project.sound.length;
        clip.offset = project.sound.sourceOffset / project.fps;
        clip.length = project.sound.length / project.fps;
        sound.soundClips.append(std::move(clip));
    }
    return BoardExport::publishFolder(folder, [&](QDir const& staging) {
        if (!scene.saveProject(staging.filePath(QFileInfo(folder).fileName() + QStringLiteral(".ecl")), error))
            return false;
        if (requireLocalSound && !project.sound.asset.isEmpty()
            && !QFileInfo(staging.filePath(QLatin1String(SceneProject::kAudio) + u'/' + project.sound.asset)).isFile())
            return fail(error, tr("Could not copy the soundtrack into the Animation scene."));
        return true;
    }, error);
}

void warning(QWidget& owner, QString const& detail)
{
    QMessageBox message(QMessageBox::Warning, tr("Animation Scene Not Exported"), detail, QMessageBox::Ok, &owner);
    message.setTextFormat(Qt::PlainText);
    message.exec();
}

bool blendsWithPrevious(BoardProject const& project, int shot)
{
    auto const& scene = project.shots[shot];
    return shot > 0 && std::min(scene.dissolve, scene.panels.first().length) > 1;
}
}

bool BoardExport::AnimationScenes::hasIncomingDissolve(BoardProject const& project, int shot)
{
    return shot > 0 && shot < project.shots.size() && !project.shots[shot].panels.isEmpty()
        && blendsWithPrevious(project, shot);
}

BoardProject BoardExport::AnimationScenes::isolate(BoardProject const& source, int shot, int begin, int end)
{
    BoardProject result = source;
    result.shots = {source.shots[shot]};
    result.shots.front().dissolve = 0;
    for (BoardPanel& panel : result.shots.front().panels)
        panel.image.clear();
    result.sound = source.sound.within(begin, end);
    return result;
}

bool BoardExport::AnimationScenes::writeFolder(BoardProject const& project, QString const& projectFile, QString const& folder,
                                               bool requireLocalSound, QString* error)
{
    return writeAnimation(project, projectFile, folder, requireLocalSound, error);
}

bool BoardExport::animation(BoardProject const& project, QString const& projectFile, QString const& folder, QString* error)
{
    return writeAnimation(project, projectFile, folder, false, error);
}

void BoardExport::selectedAnimationScene(QMainWindow& owner, BoardDocument const& document, int shot,
                                         std::function<bool()> const& canExport)
{
    BoardProject project = document.project();
    auto const spans = project.spans();
    auto const [first, end] = std::ranges::equal_range(spans, shot, {}, &BoardSpan::shot);
    if (first == end)
        return;
    if (blendsWithPrevious(project, shot)) {
        warning(owner, tr("Scene %1 begins with a dissolve from Scene %2. Export an Animatic Movie to keep the dissolve.")
            .arg(shot + 1).arg(shot));
        return;
    }
    bool const outgoingDissolve = shot + 1 < project.shots.size() && blendsWithPrevious(project, shot + 1);
    int const sourceStart = first->start;
    int const sourceEnd = (end - 1)->start + (end - 1)->length;
    auto const& panels = project.shots[shot].panels;
    bool const omittedReferences = std::any_of(panels.cbegin(), panels.cend(), [](BoardPanel const& panel) {
        return !panel.image.isEmpty();
    });
    bool const hadSound = !project.sound.asset.isEmpty();
    project = AnimationScenes::isolate(project, shot, sourceStart, sourceEnd);

    QString const projectFile = document.path();
    QString const packFile = document.packPath();
    QString const outputName = project.name + QStringLiteral(" - ") + tr("Scene %1 Animation").arg(shot + 1);
    QDialog chooser(&owner);
    chooser.setObjectName(QStringLiteral("BoardSelectedAnimationSceneOptions"));
    chooser.setWindowTitle(tr("Export Selected Scene as Animation"));
    bool changed = false;
    auto const changedProject = [&] { changed = true; };
    QObject::connect(&document, &BoardDocument::projectAboutToReset, &chooser, changedProject);
    QObject::connect(&document, &BoardDocument::projectChanged, &chooser, changedProject);
    auto const ready = [&] {
        if (!changed && document.path() == projectFile && document.packPath() == packFile)
            return canExport();
        owner.statusBar()->showMessage(tr("Animation scene not exported. The storyboard changed; open the export again."), 6000);
        return false;
    };

    auto* const layout = new QVBoxLayout(&chooser);
    auto const detail = [&](QString const& text) {
        auto* const label = new QLabel(text, &chooser);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        layout->addWidget(label);
    };
    auto* const sceneLabel = new QLabel(tr("Scene %1").arg(shot + 1), &chooser);
    auto* const sceneName = new QLineEdit(project.shots.first().name, &chooser);
    sceneName->setReadOnly(true);
    sceneName->setCursorPosition(0);
    sceneLabel->setBuddy(sceneName);
    layout->addWidget(sceneLabel);
    layout->addWidget(sceneName);
    detail(tr("Storyboard frames %1\u2013%2 become Animation frames 1\u2013%3.")
        .arg(BoardFrameNumbers::display(project.startFrame, sourceStart))
        .arg(BoardFrameNumbers::display(project.startFrame, sourceEnd - 1))
        .arg(sourceEnd - sourceStart));
    if (!project.sound.asset.isEmpty()) {
        detail(project.sound.muted
            ? tr("The overlapping soundtrack clip stays muted. The full source audio file is copied, not shortened.")
            : tr("Only the overlapping part is placed on the Animation timeline. The full source audio file is copied, not shortened."));
    } else if (hadSound) {
        detail(tr("No soundtrack overlaps these frames."));
    }
    if (outgoingDissolve)
        detail(tr("The dissolve into Scene %1 is outside this export.").arg(shot + 2));
    if (omittedReferences)
        detail(tr("Legacy panel image references are not included."));

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &chooser);
    auto* const next = buttons->button(QDialogButtonBox::Ok);
    next->setText(tr("Choose Folder..."));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &chooser, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &chooser, &QDialog::reject);
    next->setFocus();
    if (chooser.exec() != QDialog::Accepted || !ready())
        return;
    QString const startFolder = QFileInfo(packFile.isEmpty() ? projectFile : packFile).absolutePath();
    QString const parent = QFileDialog::getExistingDirectory(&owner, tr("Choose a Folder for Selected Scene Export"), startFolder);
    if (parent.isEmpty() || !ready())
        return;
    QString const output = QDir(parent).filePath(outputName);
    QString error;
    if (writeAnimation(project, projectFile, output, true, &error))
        owner.statusBar()->showMessage(tr("Exported to %1").arg(QDir::toNativeSeparators(output)), 6000);
    else
        warning(owner, error);
}
