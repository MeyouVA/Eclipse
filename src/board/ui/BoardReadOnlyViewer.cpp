#include "board/ui/BoardWindow.h"
#include "animation/ui/window/ElidedLabel.h"
#include "board/model/BoardArchive.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardPreview.h"

#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLockFile>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QVBoxLayout>
#include <algorithm>

std::optional<bool> BoardWindow::viewUnwritableProject(QString const& path)
{
    QFileInfo const info(path);
    QString const canonical = info.canonicalFilePath();
    if (!info.isFile() || info.isSymLink() || canonical.isEmpty())
        return std::nullopt;
    QString const lockPath = canonical + QStringLiteral(".lock");
    auto lockPresent = [&lockPath] {
        QFileInfo const lockInfo(lockPath);
        return lockInfo.exists() || lockInfo.isSymLink();
    };
    if (lockPresent())
        return std::nullopt;
    {
        QLockFile lock(lockPath);
        lock.setStaleLockTime(0);
        if (lock.tryLock() || lock.error() != QLockFile::PermissionError || lockPresent())
            return std::nullopt;
    }

    QString error;
    QString projectPath = canonical;
    std::unique_ptr<QTemporaryDir> unpacked;
    if (BoardPackCache::isPack(canonical)) {
        unpacked = std::make_unique<QTemporaryDir>(QDir::temp().filePath(QStringLiteral("eclipse-board-view-XXXXXX")));
        if (unpacked->isValid())
            projectPath = BoardArchive::extract(canonical, unpacked->path(), &error);
        else {
            error = tr("Could not prepare a temporary folder: %1").arg(unpacked->errorString());
            projectPath.clear();
        }
    }
    BoardProject project;
    if (projectPath.isEmpty() || !BoardProject::open(projectPath, project, &error)) {
        QMessageBox::warning(this, tr("Eclipse Storyboard"),
                             tr("Could not open %1 for viewing:\n%2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    auto const spans = project.spans();
    if (spans.isEmpty())
        return false;

    QDialog viewer(this);
    viewer.setObjectName(QStringLiteral("BoardReadOnlyViewer"));
    viewer.setWindowTitle(tr("%1 - View only - Eclipse Storyboard").arg(info.fileName()));
    viewer.setWindowFlag(Qt::WindowMaximizeButtonHint);
    viewer.resize(960, 640);
    auto* layout = new QVBoxLayout(&viewer);
    auto* notice = new ElidedLabel(&viewer);
    notice->setTextFormat(Qt::PlainText);
    notice->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    notice->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const permission = tr("View only: Eclipse cannot write to the project folder.");
    auto const showNotice = [notice, permission](QString const& warning) {
        QString const text = warning.isEmpty() ? permission : tr("%1  \u00b7  Audio: %2").arg(permission, warning);
        notice->setFullText(text.simplified(), warning.isEmpty() ? QString() : Qt::convertFromPlainText(text));
        notice->setAccessibleName(text);
    };
    showNotice({});
    layout->addWidget(notice);
    auto* preview = new BoardPreview(&viewer);
    preview->setMinimumSize(320, 180);
    layout->addWidget(preview, 1);

    auto* slider = new QSlider(Qt::Horizontal, &viewer);
    slider->setObjectName(QStringLiteral("BoardViewFrame"));
    slider->setAccessibleName(tr("Scrub timeline"));
    slider->setRange(0, spans.last().start + spans.last().length - 1);
    slider->setEnabled(slider->maximum() > slider->minimum());
    layout->addWidget(slider);
    auto* controls = new QHBoxLayout;
    layout->addLayout(controls);
    auto button = [&viewer, controls](QString const& title, char const* name) {
        auto* item = new QPushButton(title, &viewer);
        item->setObjectName(QLatin1String(name));
        item->setAutoDefault(false);
        controls->addWidget(item);
        return item;
    };
    auto* previous = button(tr("Previous Panel"), "BoardViewPreviousPanel");
    QString const playText = tr("Play"), pauseText = tr("Pause");
    auto* play = button(pauseText, "BoardViewPlay");
    int const pauseWidth = play->sizeHint().width();
    play->setText(playText);
    play->setMinimumWidth(std::max(pauseWidth, play->sizeHint().width()));
    auto* next = button(tr("Next Panel"), "BoardViewNextPanel");
    auto* position = new QLabel(&viewer);
    position->setTextFormat(Qt::PlainText);
    controls->addWidget(position, 1);
    auto* close = button(tr("Close"), "BoardViewClose");

    BoardPlayback playback(project, projectPath);
    playback.setLength(slider->maximum() + 1);
    auto spanAt = [&spans](int frame) {
        auto const after = std::upper_bound(spans.cbegin(), spans.cend(), frame,
            [](int at, BoardSpan const& span) { return at < span.start; });
        return std::prev(after);
    };
    connect(&playback, &BoardPlayback::frameChanged, &viewer, [&](int frame) {
        auto const span = spanAt(frame);
        auto const& shot = project.shots[span->shot];
        int const offset = frame - span->start;
        int const dissolve = span->shot > 0 && span->panel == 0 ? std::min(span->length, shot.dissolve) : 0;
        auto const before = offset < dissolve ? qMakePair(span->shot - 1, int(project.shots[span->shot - 1].panels.size()) - 1)
                                             : qMakePair(-1, -1);
        preview->showFrame(project, {span->shot, span->panel}, offset, before, offset < dissolve ? double(offset + 1) / dissolve : 1.0);
        QSignalBlocker const block(slider);
        slider->setValue(frame);
        previous->setEnabled(span != spans.cbegin());
        next->setEnabled(std::next(span) != spans.cend());
        qint64 const number = BoardFrameNumbers::display(project.startFrame, frame);
        slider->setAccessibleDescription(tr("Frame %1").arg(number));
        position->setText(tr("%1 · Panel %2 · Frame %3").arg(shot.name).arg(span->panel + 1).arg(number));
    });
    connect(&playback, &BoardPlayback::playingChanged, play, [play, playText, pauseText, showNotice](bool playing) {
        play->setText(playing ? pauseText : playText);
        if (!playing)
            showNotice({});
    });
    connect(&playback, &BoardPlayback::message, notice, showNotice);
    connect(slider, &QSlider::valueChanged, &viewer, [&](int frame) { playback.seek(frame); });
    connect(play, &QPushButton::clicked, &playback, &BoardPlayback::toggle);
    connect(previous, &QPushButton::clicked, &viewer, [&] {
        auto const span = spanAt(playback.frame());
        if (span != spans.cbegin())
            playback.seek(std::prev(span)->start);
    });
    connect(next, &QPushButton::clicked, &viewer, [&] {
        auto const after = std::next(spanAt(playback.frame()));
        if (after != spans.cend())
            playback.seek(after->start);
    });
    connect(close, &QPushButton::clicked, &viewer, &QDialog::accept);
    int const start = int(std::distance(spans.cbegin(), std::find_if(spans.cbegin(), spans.cend(), [&project](BoardSpan const& span) {
        return span.shot == project.view.shot && span.panel == project.view.panel;
    })));
    playback.seek(start < spans.size() ? spans[start].start : 0);
    viewer.exec();
    playback.stop();
    return true;
}
