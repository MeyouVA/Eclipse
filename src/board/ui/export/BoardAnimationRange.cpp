#include "board/ui/export/BoardExport.h"
#include "board/ui/export/BoardAnimationBatch.h"
#include "board/ui/export/BoardAnimationSceneWriter.h"
#include "board/ui/export/BoardExportFiles.h"
#include "board/model/BoardDocument.h"
#include "board/ui/BoardFrameNumbers.h"
#include "audio/sound/Sound.h"
#include "model/scene/AnimationHandoff.h"
#include "model/scene/TextureBank.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QSpinBox>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {
namespace Transfer = BoardExport::AnimationScenes;
namespace Batch = BoardExport::AnimationBatch;
namespace Handoff = animation_handoff;

QString tr(char const* message)
{
    return QCoreApplication::translate("BoardExport", message);
}

struct Shot {
    int ordinal;
    int begin;
    int end;
    BoardSound sound;
};

QString batchFolder(QVector<Shot> const& shots)
{
    return QStringLiteral("Animation Scenes %1-%2").arg(Handoff::padded(shots.front().ordinal), Handoff::padded(shots.back().ordinal));
}

QString boardFrames(BoardProject const& project, Shot const& shot)
{
    return QStringLiteral("%1\u2013%2").arg(BoardFrameNumbers::display(project.startFrame, shot.begin))
        .arg(BoardFrameNumbers::display(project.startFrame, shot.end - 1));
}

QString animationFrames(Shot const& shot)
{
    return QStringLiteral("1\u2013%1").arg(shot.end - shot.begin);
}

QString audioLabel(Shot const& shot)
{
    return shot.sound.asset.isEmpty() ? tr("None") : shot.sound.muted ? tr("Muted") : tr("Included");
}

bool portableArt(Drawing const& drawing)
{
    if (!drawing.model.isEmpty())
        return false;
    for (Picture const& picture : drawing.pictures)
        if (picture.linked || picture.image.isNull())
            return false;
    auto const installedTexture = [](auto const& mark) { return mark.texture >= TextureBank::kFirst; };
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        auto const& strokes = drawing.strokesOf(sheet);
        if (std::any_of(strokes.cbegin(), strokes.cend(), installedTexture))
            return false;
        for (Fill const& fill : drawing.fillsOf(sheet))
            if (installedTexture(fill) || std::any_of(fill.contours.cbegin(), fill.contours.cend(), installedTexture))
                return false;
    }
    return true;
}

QString preflight(BoardProject const& board, QVector<Shot> const& range)
{
    if (range.isEmpty())
        return tr("Choose an ordered range of scenes.");
    if (range.back().end - range.front().begin > Handoff::maxFrames)
        return tr("This range is too long for one batch. Export it in shorter ranges.");
    for (Shot const& shot : range) {
        int const index = shot.ordinal - 1;
        if (Transfer::hasIncomingDissolve(board, index))
            return tr("Scene %1 depends on a dissolve from Scene %2. Use an Animatic Movie to keep that transition.")
                .arg(shot.ordinal).arg(index);
        auto const& panels = board.shots[index].panels;
        if (panels.isEmpty())
            return tr("Scene %1 has no panels.").arg(shot.ordinal);
        for (int p = 0; p < panels.size(); ++p) {
            if (!panels[p].image.isEmpty())
                return tr("Scene %1, panel %2 uses a legacy image reference. Export an Animatic Movie or use embedded artwork.")
                    .arg(shot.ordinal).arg(p + 1);
            if (panels[p].layers.isEmpty())
                return tr("Scene %1, panel %2 has no editable layers.").arg(shot.ordinal).arg(p + 1);
            for (BoardLayer const& layer : panels[p].layers)
                if (!portableArt(layer.drawing))
                    return tr("Scene %1, panel %2 has artwork that cannot be made portable in this batch.")
                        .arg(shot.ordinal).arg(p + 1);
        }
    }
    return {};
}

bool writeIndex(QDir const& folder, BoardProject const& project, QVector<Shot> const& range, QString* error)
{
    QString title = tr("Editable Animation handoff");
    QString html = QStringLiteral(
        "<!doctype html>\n<html><head><meta charset=\"utf-8\"><title>%1</title>"
        "<style>body{font:16px system-ui;margin:2rem;color:#25242a}table{border-collapse:collapse;width:100%}"
        "th,td{text-align:left;padding:.55rem;border-bottom:1px solid #ddd}th{background:#f3f3f6}"
        "a{color:#294990}.name{white-space:pre-wrap}</style></head><body><h1>%1</h1>\n"
        "<p class=\"name\">%2</p><p>%3</p>")
        .arg(title.toHtmlEscaped(), project.name.toHtmlEscaped(),
             tr("Each file is a separate editable Eclipse Animation project starting at frame 1. Keep each scene folder with its files.")
                .toHtmlEscaped());
    html += QStringLiteral("<p>%1</p>").arg(tr("Scene range: %1\u2013%2. Frame rate: %3 fps.")
        .arg(range.front().ordinal).arg(range.back().ordinal).arg(project.fps, 0, 'g', 15).toHtmlEscaped());
    if (std::any_of(range.cbegin(), range.cend(), [](Shot const& shot) { return !shot.sound.asset.isEmpty(); }))
        html += QStringLiteral("<p>%1</p>").arg(tr("Each included audio file is the full original recording, even when the Animation timeline uses only an excerpt.")
            .toHtmlEscaped());
    if (range.back().ordinal < project.shots.size() && Transfer::hasIncomingDissolve(project, range.back().ordinal))
        html += QStringLiteral("<p>%1</p>").arg(tr("The dissolve into Scene %1 is outside this batch.")
            .arg(range.back().ordinal + 1).toHtmlEscaped());
    html += QStringLiteral("<table><thead><tr><th>%1</th><th>%2</th><th>%3</th><th>%4</th><th>%5</th></tr></thead><tbody>\n")
        .arg(tr("Scene").toHtmlEscaped(), tr("Storyboard frames").toHtmlEscaped(), tr("Animation frames").toHtmlEscaped(),
             tr("Soundtrack").toHtmlEscaped(), tr("Project file").toHtmlEscaped());
    for (Shot const& shot : range) {
        QString const path = Handoff::scenePath(shot.ordinal);
        QString const label = tr("Scene %1: %2").arg(QString::number(shot.ordinal), project.shots[shot.ordinal - 1].name);
        html += QStringLiteral("<tr><td class=\"name\">%1</td><td>%2</td><td>%3</td><td>%4</td><td><a href=\"%5\">%5</a></td></tr>\n")
            .arg(label.toHtmlEscaped(), boardFrames(project, shot), animationFrames(shot), audioLabel(shot).toHtmlEscaped(), path);
    }
    html += QStringLiteral("</tbody></table></body></html>\n");
    QSaveFile file(folder.filePath(QStringLiteral("index.html")));
    QByteArray const bytes = html.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return BoardExport::fail(error, tr("Could not write the batch index."));
    return true;
}

bool writeManifest(QDir const& folder, BoardProject const& project, QVector<Shot> const& range, QString* error)
{
    QVector<Handoff::Shot> entries;
    for (Shot const& shot : range) {
        QFile file(folder.filePath(Handoff::scenePath(shot.ordinal)));
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
            return BoardExport::fail(error, tr("Could not verify the exported file for Scene %1.").arg(shot.ordinal));
        entries.append({shot.ordinal, BoardFrameNumbers::display(project.startFrame, shot.begin), shot.end - shot.begin, hash.result()});
    }
    QByteArray const bytes = Handoff::encode(entries);
    QSaveFile file(folder.filePath(QLatin1String(Handoff::manifestFile)));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return BoardExport::fail(error, tr("Could not write the handoff manifest."));
    return true;
}

void warning(QWidget& owner, QString const& message)
{
    QMessageBox m(QMessageBox::Warning, tr("Scene Batch Not Exported"), message, QMessageBox::Ok, &owner);
    m.setTextFormat(Qt::PlainText);
    m.exec();
}
}

void BoardExport::selectedAnimationRange(QMainWindow& owner, BoardDocument const& document, int currentShot,
                                         std::function<bool()> const& canExport)
{
    BoardProject const snapshot = document.project();
    int const count = int(snapshot.shots.size());
    if (!count)
        return;
    QString const projectFile = document.path();
    QString const packFile = document.packPath();
    QVector<QPair<int, int>> bounds(count, {0, 0});
    for (BoardSpan const& span : snapshot.spans()) {
        if (!span.panel)
            bounds[span.shot].first = span.start;
        bounds[span.shot].second = span.start + span.length;
    }
    QDialog dialog(&owner);
    dialog.setObjectName(QStringLiteral("BoardAnimationRangeOptions"));
    dialog.setWindowTitle(tr("Export Scene Range as Animation Projects"));
    bool changed = false;
    auto const markChanged = [&] { changed = true; };
    QObject::connect(&document, &BoardDocument::projectAboutToReset, &dialog, markChanged);
    QObject::connect(&document, &BoardDocument::projectChanged, &dialog, markChanged);
    auto const ready = [&] {
        if (changed || document.path() != projectFile || document.packPath() != packFile) {
            owner.statusBar()->showMessage(tr("Scene batch not exported. The storyboard changed; open the export again."), 6000);
            return false;
        }
        return canExport();
    };

    auto* const layout = new QVBoxLayout(&dialog);
    auto const detail = [&](QString const& text) {
        auto* const label = new QLabel(text, &dialog);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        layout->addWidget(label);
        return label;
    };
    detail(tr("Create one editable Animation project per scene in a new folder with an index."));
    auto* const choices = new QFormLayout;
    layout->addLayout(choices);
    auto const spin = [&](QString const& label, QLatin1StringView id) {
        auto* const box = new QSpinBox(&dialog);
        box->setObjectName(id);
        box->setRange(1, count);
        box->setValue(std::clamp(currentShot + 1, 1, count));
        choices->addRow(label, box);
        return box;
    };
    auto* const first = spin(tr("First scene"), QLatin1String("BoardAnimationRangeFirst"));
    auto* const last = spin(tr("Last scene"), QLatin1String("BoardAnimationRangeLast"));
    auto* const preview = new QTreeWidget(&dialog);
    preview->setObjectName(QStringLiteral("BoardAnimationRangePreview"));
    preview->setAccessibleName(tr("Scenes in the export range"));
    preview->setHeaderLabels({tr("Scene"), tr("Storyboard frames"), tr("Animation frames")});
    preview->setRootIsDecorated(false);
    preview->setUniformRowHeights(true);
    preview->setMinimumHeight(100);
    preview->header()->setStretchLastSection(false);
    preview->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    preview->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    preview->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(preview, 1);
    auto* const notice = detail(QString());
    notice->setObjectName(QStringLiteral("BoardAnimationRangeDetails"));
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto* const next = buttons->button(QDialogButtonBox::Ok);
    next->setText(tr("Choose Folder..."));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    QVector<Shot> range;
    auto const refresh = [&] {
        range.clear();
        preview->clear();
        int const size = last->value() - first->value() + 1;
        if (size < 1 || size > Handoff::maxScenes) {
            notice->setText(size < 1 ? tr("First scene must come before or match last scene.")
                : tr("Choose up to %1 scenes for one batch.").arg(Handoff::maxScenes));
            next->setEnabled(false);
            return;
        }
        for (int number = first->value(); number <= last->value(); ++number) {
            auto const [begin, end] = bounds[number - 1];
            range.append({number, begin, end, snapshot.sound.within(begin, end)});
            QString const label = tr("Scene %1: %2").arg(QString::number(number), snapshot.shots[number - 1].name);
            auto* const row = new QTreeWidgetItem(preview, {label, boardFrames(snapshot, range.back()), animationFrames(range.back())});
            row->setToolTip(0, QStringLiteral("<qt>%1</qt>").arg(label.toHtmlEscaped()));
            row->setData(0, Qt::AccessibleTextRole, label);
        }
        QString const rejection = preflight(snapshot, range);
        next->setEnabled(rejection.isEmpty());
        if (!rejection.isEmpty()) {
            notice->setText(rejection);
            return;
        }
        bool const copiesAudio = std::any_of(range.cbegin(), range.cend(), [](Shot const& shot) { return !shot.sound.asset.isEmpty(); });
        QString text = tr("New folder: %1").arg(batchFolder(range));
        if (copiesAudio)
            text += u'\n' + tr("Each overlapping clip keeps its timing and mute state. Each affected scene gets the full 16-bit PCM WAV file.");
        if (range.back().ordinal < count && Transfer::hasIncomingDissolve(snapshot, range.back().ordinal))
            text += u'\n' + tr("The dissolve into Scene %1 is outside this batch.").arg(range.back().ordinal + 1);
        notice->setText(text);
    };
    QObject::connect(first, &QSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(last, &QSpinBox::valueChanged, &dialog, refresh);
    refresh();
    first->setFocus();
    dialog.resize(std::min(600, owner.screen()->availableGeometry().width() - 24), 344);
    if (dialog.exec() != QDialog::Accepted || !next->isEnabled() || range.isEmpty() || !ready())
        return;
    QString const start = QFileInfo(packFile.isEmpty() ? projectFile : packFile).absolutePath();
    QString const parent = QFileDialog::getExistingDirectory(&owner, tr("Choose a Folder for the Animation Scene Batch"), start);
    if (parent.isEmpty() || !ready())
        return;

    QString const destination = QDir(parent).filePath(batchFolder(range));
    if (QFileInfo(destination).isJunction()) {
        warning(owner, tr("A folder already occupies the batch name. Choose another destination."));
        return;
    }
    QString error;
    bool const published = publishFolder(destination, [&](QDir const& staging) {
        int const copies = int(std::count_if(range.cbegin(), range.cend(), [](Shot const& shot) { return !shot.sound.asset.isEmpty(); }));
        Batch::LocalSound sound;
        if (!Batch::copyPortableSound(snapshot, projectFile, staging, copies, sound, &error))
            return false;
        qint64 const availableFrames = qint64(std::ceil(double(sound.framesAtPlaybackRate) / SoundData::kRate * snapshot.fps));
        for (Shot const& shot : range)
            if (!shot.sound.asset.isEmpty() && qint64(shot.sound.sourceOffset) + shot.sound.length > availableFrames)
                return fail(&error, tr("The soundtrack is too short for the clip used by Scene %1.").arg(shot.ordinal));

        for (Shot const& shot : range) {
            auto const piece = Transfer::isolate(snapshot, shot.ordinal - 1, shot.begin, shot.end);
            QString sceneError;
            if (!Transfer::writeFolder(piece, sound.projectFile, staging.filePath(Handoff::sceneStem(shot.ordinal)), true, &sceneError))
                return fail(&error, tr("Could not export Scene %1: %2").arg(QString::number(shot.ordinal), sceneError));
        }
        if (!writeIndex(staging, snapshot, range, &error) || !writeManifest(staging, snapshot, range, &error))
            return false;
        if (!sound.unchanged())
            return fail(&error, tr("The storyboard soundtrack changed during the export. Start the export again."));
        return ready();
    }, &error);
    if (published)
        owner.statusBar()->showMessage(tr("Exported %1 Animation scenes to %2.")
            .arg(QString::number(range.size()), QDir::toNativeSeparators(destination)), 6000);
    else if (!error.isEmpty())
        warning(owner, error);
}
