// Eclipse - the main window: files - new, open, recent, save, export a movie, closing.
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QColorDialog>
#include "animation/ui/window/MainWindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QSettings>
#include <QSpinBox>
#include <QCheckBox>
#include <QJsonDocument>
#include "model/scene/AtomicFile.h"

#include "actions/manager/ActionManager.h"
#include "actions/dialogs/ShortcutsDialog.h"
#include "audio/sound/Sound.h"
#include "model/media/MediaFormats.h"
#include "model/document/Commands.h"
#include "canvas/Canvas.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/io/MovieExport.h"
#include "animation/ui/panels/ColourSpaceBox.h"
#include "animation/ui/views/NodeView.h"
#include "animation/ui/panels/SubstitutionPanel.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/WelcomeDialog.h"
#include "animation/ui/timeline/FunctionView.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/views/DepthView.h"
#include "animation/ui/views/LipSyncView.h"
#include "animation/ui/views/PerspectiveView.h"

#include "animation/ui/window/MainWindowPrivate.h"
#include <QStatusBar>

namespace {
void warnAboutClosingWithText(MainWindow& window)
{
    QMessageBox::information(&window, MainWindow::tr("Unfinished Text"),
                             MainWindow::tr("Finish or cancel the active text in Camera or Drawing before closing. "
                                            "Return finishes editing; Escape cancels it."));
}

void warnAboutCreatingWithText(MainWindow& window)
{
    QMessageBox::information(&window, MainWindow::tr("Unfinished Text"),
                             MainWindow::tr("Finish or cancel the active text in Camera or Drawing before creating a new scene. "
                                            "Return finishes editing; Escape cancels it."));
}
}

bool MainWindow::confirmDiscard()
{
    if (!m_document->unsaved())
        return true;
    QMessageBox::StandardButton const answer =
        QMessageBox::warning(this, tr("Eclipse"), tr("The scene has unsaved changes. Save them?"),
                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return onActionSave();
    return answer == QMessageBox::Discard;
}

bool MainWindow::hasSceneTextEditor() const
{
    Canvas const* const drawing = drawingWindowView();
    return (m_canvas && m_canvas->textEntryActive()) || (drawing && drawing->textEntryActive());
}

bool MainWindow::confirmDiscardForSceneOpen()
{
    // A live editor is handled at replacement, without first saving only part of the old scene.
    return hasSceneTextEditor() || confirmDiscard();
}

bool MainWindow::checkSceneOpenText(QString* error)
{
    if (!hasSceneTextEditor())
        return true;
    QString const message = tr("Finish or cancel the active text in Camera or Drawing, then open the scene again. "
                               "Return finishes editing; Escape cancels it.");
    if (error)
        *error = message;
    else
        QMessageBox::information(this, tr("Unfinished Text"), message);
    return false;
}

void MainWindow::onActionNewScene()
{
    // The form of the welcome window, without the scenes to open.
    WelcomeDialog form(ActionManager::defaultDirectory(), this, true);
    if (editingTemplate() && !onActionLeaveTemplateEdit())
        return;
    if (form.exec() != QDialog::Accepted || form.choice() != WelcomeDialog::CreateScene)
        return;
    // The validated form has not created the scene yet. Do not save only part of the current scene.
    if (hasSceneTextEditor()) {
        warnAboutCreatingWithText(*this);
        return;
    }
    if (!confirmDiscard())
        return;
    Resolution const size = form.resolution();
    createScene(form.path(), size.width, size.height, size.fps, size.fov);
}

void MainWindow::onActionCloseScene()
{
    // The scene goes and the welcome window comes back, as when the program starts.  (Not while a template is edited.)
    if (editingTemplate()) {
        statusBar()->showMessage(tr("A template is being edited: use File > Close Template Edition."), 5000);
        return;
    }
    if (hasSceneTextEditor()) {
        warnAboutClosingWithText(*this);
        return;
    }
    if (!confirmDiscard() || !restoreWorkspacePreview())
        return;
    stop();
    leaveDatabaseScene();
    m_path.clear();
    m_document->reset(Scene());
    m_timeline->setCurrentCell(0, 0);
    placeCameraView();
    updateTitle();
    onActionShowWelcome();
}

bool MainWindow::createScene(QString const& path, int width, int height, double fps, double fov)
{
    if (!restoreWorkspacePreview())
        return false;
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        QMessageBox::critical(this, tr("Eclipse"), tr("Could not make the folder %1.").arg(QDir::toNativeSeparators(QFileInfo(path).absolutePath())));
        return false;
    }
    stop();
    Scene scene;
    scene.width = width;
    scene.height = height;
    scene.fps = fps;
    scene.fov = std::clamp(fov > 0.0 ? fov : Layer::kDefaultFov, m_document->minimumFov(), m_document->maximumFov());
    leaveDatabaseScene();
    m_path.clear();
    m_document->reset(scene);
    m_timeline->setCurrentCell(0, 0);
    placeCameraView();
    updateTitle();
    return saveTo(path);
}

void MainWindow::onActionShowWelcome()
{
    WelcomeDialog welcome(ActionManager::defaultDirectory(), isVisible() ? this : nullptr);
    bool const accepted = welcome.exec() == QDialog::Accepted;
    if (accepted && welcome.choice() == WelcomeDialog::CreateScene && hasSceneTextEditor()) {
        warnAboutCreatingWithText(*this);
        return;
    }
    if (accepted && !isVisible()) {
        show();
        QApplication::processEvents();  // the views get their sizes before a scene is fitted to them
    }
    // Get Help / Getting Started: the page, over the window as it is.
    if (accepted && welcome.choice() == WelcomeDialog::ShowHelp) {
        showHelp(welcome.helpTopic() == QLatin1String("index.html") ? QString() : welcome.helpTopic());
        return;
    }
    if (!accepted || !(welcome.choice() == WelcomeDialog::OpenScene ? confirmDiscardForSceneOpen() : confirmDiscard()))
        return;
    if (welcome.choice() == WelcomeDialog::OpenScene) {
        openFile(welcome.path());
    } else if (welcome.choice() == WelcomeDialog::CreateScene) {
        Resolution const size = welcome.resolution();
        createScene(welcome.path(), size.width, size.height, size.fps, size.fov);
    }
}

bool MainWindow::openFile(QString const& path)
{
    // (A template being edited is closed first; then the scene put aside is the one asked about.)
    if (editingTemplate() && (!checkSceneOpenText() || !onActionLeaveTemplateEdit() || !confirmDiscard()))
        return false;
    Scene scene;
    QString error;
    if (!Scene::load(path, scene, &error)) {
        QMessageBox::critical(this, tr("Eclipse"), tr("Could not open %1:\n%2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    if (!checkSceneOpenText() || !restoreWorkspacePreview())
        return false;
    bool const oldFile = !Scene::lastLoadUsedFolder();
    QStringList const missing = Scene::lastMissingFiles();
    stop();
    if (!m_openingFromDatabase)
        leaveDatabaseScene();
    m_path = path;
    m_document->reset(scene);
    m_timeline->setCurrentCell(int(scene.layers.size()) - 1, 0);
    m_canvas->setCurrentCell(layer(), frame());
    placeCameraView();
    updateTitle();
    addRecent(path);
    QJsonObject const ui = scene.uiState;
    QString const opened = m_path;
    QTimer::singleShot(0, this, [this, opened, ui] {
        if (m_path == opened)
            restoreProjectUi(ui);
    });
    if (!missing.isEmpty())
        QMessageBox::warning(this, tr("Eclipse"), tr("%n file(s) of the scene's folder could not be read; what they held is left empty:\n%1", nullptr, int(missing.size()))
                                                      .arg(missing.mid(0, 12).join(QLatin1Char('\n'))));
    if (oldFile)
        offerSceneFolder();
    return true;
}

QString MainWindow::sceneFolderPath(QString const& path)
{
    // A scene keeps a folder of its own, named as it is: one that is not in it yet goes into one, beside where it was.
    QFileInfo const info(path);
    QString const name = info.completeBaseName();
    if (info.absoluteDir().dirName().compare(name, Qt::CaseInsensitive) == 0)
        return info.absoluteFilePath();
    return info.absoluteDir().filePath(name + QLatin1Char('/') + info.fileName());
}

void MainWindow::offerSceneFolder()
{
    if (!settings().value(QStringLiteral("prefs/askConvertScenes"), true).toBool())
        return;
    QString const target = sceneFolderPath(m_path);
    bool const moves = QDir::cleanPath(target) != QDir::cleanPath(QFileInfo(m_path).absoluteFilePath());
    QString const kept = QFileInfo(m_path).absoluteDir().filePath(QFileInfo(m_path).completeBaseName() + QStringLiteral("_single-file.") + QFileInfo(m_path).suffix());
    QString const question = tr("This scene is in the older format, kept all in one file.\n\n"
                                "Convert it to a scene folder? Each drawing gets a file of its own under elements/, the palettes go in palette-library/ "
                                "and renders in frames/.\n\n%1")
                                 .arg(moves ? tr("The scene folder will be made at:\n%1\n(the old file stays where it is).").arg(QDir::toNativeSeparators(QFileInfo(target).absolutePath()))
                                            : tr("The old file is kept as %1.").arg(QFileInfo(kept).fileName()));
    if (QMessageBox::question(this, tr("Convert Scene"), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
        return;
    QString error;
    if (moves) {
        if (QFileInfo::exists(target)) {
            QMessageBox::warning(this, tr("Convert Scene"), tr("%1 is there already; the scene was not converted.").arg(QDir::toNativeSeparators(target)));
            return;
        }
        QDir().mkpath(QFileInfo(target).absolutePath());
    } else {
        QFile::remove(kept);
        if (!QFile::copy(m_path, kept)) {
            QMessageBox::warning(this, tr("Convert Scene"), tr("Could not keep the old file as %1; the scene was not converted.").arg(QDir::toNativeSeparators(kept)));
            return;
        }
    }
    bool const keepBackup = m_keepBackup;
    m_keepBackup = false;           // (the old file is kept already)
    bool const saved = saveTo(target);
    m_keepBackup = keepBackup;
    if (saved)
        statusBar()->showMessage(tr("Converted to a scene folder: %1").arg(QDir::toNativeSeparators(target)), 8000);
}

void MainWindow::onActionOpenScene()
{
    bool const deferDiscard = hasSceneTextEditor();
    if (!deferDiscard && !confirmDiscard())
        return;
    QString const path = QFileDialog::getOpenFileName(this, tr("Open Scene"), QFileInfo(m_path).path(), kFilter);
    if (path.isEmpty() || (deferDiscard && !confirmDiscardForSceneOpen()))
        return;
    openFile(path);
}

void MainWindow::addRecent(QString const& path)
{
    QSettings s = settings();
    QStringList recent = s.value(QStringLiteral("recentFiles")).toStringList();
    QString const clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    recent.removeAll(clean);
    recent.prepend(clean);
    while (recent.size() > 10)
        recent.removeLast();
    s.setValue(QStringLiteral("recentFiles"), recent);
}

void MainWindow::onShowRecent(QMenu* menu)
{
    menu->clear();
    QStringList const recent = settings().value(QStringLiteral("recentFiles")).toStringList();
    for (QString const& path : recent) {
        QAction* const a = menu->addAction(QDir::toNativeSeparators(path).replace(QLatin1String("&"), QLatin1String("&&")));
        connect(a, &QAction::triggered, this, [this, path] {
            if (confirmDiscardForSceneOpen())
                openFile(path);
        });
    }
    if (!recent.isEmpty())
        menu->addSeparator();
    QAction* const clear = menu->addAction(tr("Clear"));
    clear->setEnabled(!recent.isEmpty());
    connect(clear, &QAction::triggered, this, [] { settings().remove(QStringLiteral("recentFiles")); });
}

bool MainWindow::saveTo(QString const& path)
{
    QString error;
    // The file as it was, kept beside it (with ~ after its name) before it is saved over.
    if (m_keepBackup && QFileInfo::exists(path)) {
        if (!AtomicFile::replaceFrom(path, path + QLatin1Char('~'), &error)) {
            QMessageBox::critical(this, tr("Eclipse"), tr("Could not save the backup:\n%1").arg(error));
            return false;
        }
    }
    Scene saved = m_document->wholeScene();
    saved.uiState = projectUiState();
    if (!saved.saveProject(path, &error)) {
        QMessageBox::critical(this, tr("Eclipse"), tr("Could not save %1:\n%2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    m_path = path;
    m_document->setSaved();
    updateTitle();
    addRecent(path);
    statusBar()->showMessage(tr("Saved %1").arg(QDir::toNativeSeparators(path)), 4000);
    return true;
}

bool MainWindow::onActionSave()
{
    if (editingTemplate()) {
        QString error;
        bool const saved = saveEditedTemplate(&error);
        if (!saved && !error.isEmpty())
            QMessageBox::critical(this, tr("Eclipse"), tr("The template could not be saved.\n%1").arg(error));
        return saved;
    }
    // (A scene from the database: saved back to it, as a new version.)
    if (!m_dbScene.isEmpty()) {
        QString error;
        if (saveToDatabase(QString(), &error) > 0)
            return true;
        QMessageBox::warning(this, tr("Eclipse"), error);
        return false;
    }
    // The project writer only serializes committed artwork.
    if (hasSceneTextEditor()) {
        QMessageBox::information(this, tr("Unfinished Text"),
                                 tr("The scene was not saved. Finish or cancel the active text in Camera or Drawing, then save again. "
                                    "Return finishes editing; Escape cancels it."));
        return false;
    }
    return m_path.isEmpty() ? onActionSaveAs() : saveTo(m_path);
}

bool MainWindow::onActionSaveAs()
{
    if (editingTemplate())
        return false;   // (a template is saved into its own file)
    QString path = QFileDialog::getSaveFileName(this, tr("Save Scene"), m_path.isEmpty() ? QStringLiteral("scene.ecl") : m_path, kFilter);
    if (path.isEmpty())
        return false;
    if (hasSceneTextEditor()) {
        QMessageBox::information(this, tr("Unfinished Text"),
                                 tr("The scene was not saved. Finish or cancel the active text in Camera or Drawing, then try Save As again. "
                                    "Return finishes editing; Escape cancels it."));
        return false;
    }
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".ecl");
    path = sceneFolderPath(path);
    QDir().mkpath(QFileInfo(path).absolutePath());
    return saveTo(path);
}

void MainWindow::onActionExportMovie()
{
    QString start = m_path.isEmpty() ? QStringLiteral("scene.mp4") : QFileInfo(m_path).path() + QStringLiteral("/frames/") + QFileInfo(m_path).completeBaseName() + QStringLiteral(".mp4");
    QString selected;
    QString path = QFileDialog::getSaveFileName(this,tr("Export Movie"),start,MediaFormats::videoFilter(true),&selected,QFileDialog::HideNameFilterDetails);
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty()) {
        QString suffix=QStringLiteral("mp4");
        for(auto const& format : MediaFormats::videoFormats()) if(selected.startsWith(format.name+QLatin1Char(' '))) suffix=format.suffix;
        path+=QLatin1Char('.')+suffix;
    }
    // Which frames, how big, how fine.
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Export Movie"));
    QFormLayout* const form = new QFormLayout(&dialog);
    int const frames = m_document->scene().frameCount();
    QSpinBox* const first = new QSpinBox(&dialog);
    first->setObjectName(QStringLiteral("MovieFirst"));
    first->setRange(1, frames);
    QSpinBox* const last = new QSpinBox(&dialog);
    last->setObjectName(QStringLiteral("MovieLast"));
    last->setRange(1, frames);
    last->setValue(frames);
    connect(first, &QSpinBox::valueChanged, last, [last](int v) { last->setMinimum(v); });
    QComboBox* const size = new QComboBox(&dialog);
    size->setObjectName(QStringLiteral("MovieSize"));
    for (int percent : {200, 100, 75, 50, 33, 25})
        size->addItem(tr("%1 %  (%2 x %3)").arg(percent).arg(m_document->scene().width * percent / 100).arg(m_document->scene().height * percent / 100), percent);
    size->setCurrentIndex(1);
    // ... or a size of one's own: so many pixels wide, the height following the shape of the scene.
    size->addItem(tr("Custom"), 0);
    QSpinBox* const custom = new QSpinBox(&dialog);
    custom->setObjectName(QStringLiteral("MovieCustomWidth"));
    custom->setRange(16, 16384);
    custom->setSuffix(tr(" pixels wide"));
    custom->setValue(m_document->scene().width);
    custom->setEnabled(false);
    QSpinBox* const customHeight = new QSpinBox(&dialog);
    customHeight->setObjectName(QStringLiteral("MovieCustomHeight"));
    customHeight->setRange(16, 16384);
    customHeight->setSuffix(tr(" pixels high"));
    customHeight->setValue(m_document->scene().height);
    customHeight->setEnabled(false);
    connect(size, &QComboBox::currentIndexChanged, custom, [size, custom, customHeight] {
        custom->setEnabled(size->currentData().toInt() == 0);
        customHeight->setEnabled(size->currentData().toInt() == 0);
    });
    // (The height follows the width, keeping the shape of the scene, until it is changed itself.)
    int const sceneWidth = m_document->scene().width, sceneHeight = m_document->scene().height;
    connect(custom, &QSpinBox::valueChanged, customHeight, [customHeight, sceneWidth, sceneHeight](int w) {
        QSignalBlocker hold(customHeight);
        customHeight->setValue(std::max(16, int(std::lround(double(w) * sceneHeight / std::max(1, sceneWidth)))));
    });
    // Most codecs take only even sizes: an odd one is padded by a pixel, as the note says.
    QLabel* const evenNote = new QLabel(&dialog);
    evenNote->setObjectName(QStringLiteral("MovieEvenNote"));
    evenNote->setWordWrap(true);
    auto showEven = [evenNote, size, custom, customHeight, sceneWidth, sceneHeight] {
        int const percent = size->currentData().toInt();
        int const w = percent == 0 ? custom->value() : int(std::lround(sceneWidth * percent / 100.0));
        int const h = percent == 0 ? customHeight->value() : int(std::lround(sceneHeight * percent / 100.0));
        evenNote->setText(w % 2 || h % 2 ? tr("Note: export in most formats is only possible in even resolution width and height. "
                                              "The exported video will be padded accordingly: selected resolution %1 x %2, exported %3 x %4.")
                                               .arg(w).arg(h).arg(w + w % 2).arg(h + h % 2)
                                         : QString());
    };
    connect(size, &QComboBox::currentIndexChanged, evenNote, showEven);
    connect(custom, &QSpinBox::valueChanged, evenNote, showEven);
    connect(customHeight, &QSpinBox::valueChanged, evenNote, showEven);
    QComboBox* const quality = new QComboBox(&dialog);
    quality->setObjectName(QStringLiteral("MovieQuality"));
    quality->addItem(tr("Fine (largest file)"), 18);
    quality->addItem(tr("Medium"), 23);
    quality->addItem(tr("Small file"), 28);
    QString const movieKind = QFileInfo(path).suffix().toLower();
    quality->setEnabled(movieKind != QLatin1String("gif"));
    // The codec (a .mp4 or a .mov), how long the encoder takes, and the sound's bit rate.
    QComboBox* const codec = new QComboBox(&dialog);
    codec->setObjectName(QStringLiteral("MovieCodec"));
    if(auto const* format=MediaFormats::video(movieKind)) {
        for(int id : format->codecs) if(auto const* entry=MediaFormats::videoCodec(id)) codec->addItem(entry->name,id);
        codec->setCurrentIndex(codec->findData(format->defaultCodec));
    }
    codec->setEnabled(codec->count()>1);
    QComboBox* const timecode = new QComboBox(&dialog);
    timecode->setObjectName(QStringLiteral("MovieTimecode"));
    timecode->addItems({tr("None"), tr("Print Timecode"), tr("Print Frame number"), tr("Print Timecode and Frame number")});
    timecode->setToolTip(tr("The time code (hours:minutes:seconds:frames) or the frame's number written on each frame, in the font of Preferences > General: Time Code Font."));
    // The background of the movie (Export Video Bg Colour), kept for the next export.
    QPushButton* const background = new QPushButton(&dialog);
    background->setObjectName(QStringLiteral("MovieBackground"));
    QColor const keptBackground(settings().value(QStringLiteral("prefs/exportVideoBackground")).toString());
    auto showBackground = [background](QColor const& c) {
        background->setProperty("colour", c);
        background->setText(c.isValid() ? c.name() : tr("The scene's"));
    };
    showBackground(keptBackground);
    connect(background, &QPushButton::clicked, &dialog, [&dialog, background, showBackground] {
        QColor const chosen = QColorDialog::getColor(background->property("colour").value<QColor>(), &dialog, tr("Export Video Bg Colour"));
        if (chosen.isValid())
            showBackground(chosen);
    });
    QCheckBox* const transparent = new QCheckBox(tr("Transparent background"), &dialog);
    transparent->setObjectName(QStringLiteral("MovieTransparentBackground"));
    transparent->setChecked(movieKind == QLatin1String("mov"));
    transparent->setToolTip(tr("Keeps empty areas transparent and preserves layer translucency."));
    QComboBox* const speed = new QComboBox(&dialog);
    speed->setObjectName(QStringLiteral("MovieSpeed"));
    speed->addItem(tr("Fast"), 0);
    speed->addItem(tr("Medium"), 1);
    speed->addItem(tr("Slow (smaller file)"), 2);
    speed->setCurrentIndex(1);
    speed->setEnabled(movieKind != QLatin1String("gif"));
    QComboBox* const audio = new QComboBox(&dialog);
    audio->setObjectName(QStringLiteral("MovieAudio"));
    for (int kbps : {128, 192, 256, 320})
        audio->addItem(tr("%1 kb/s").arg(kbps), kbps);
    audio->setCurrentIndex(1);
    audio->setEnabled(movieKind != QLatin1String("gif"));
    auto codecChanged = [codec, quality, speed, audio, transparent, movieKind] {
        int const id=codec->currentData().toInt();
        bool const prores=id==MediaFormats::ProRes422 || id==MediaFormats::ProRes4444 || id==MediaFormats::DnxHD || id==MediaFormats::DnxHR || id==MediaFormats::Png || id==MediaFormats::Animation || id==MediaFormats::Uncompressed;
        quality->setEnabled(!prores && movieKind != QLatin1String("gif"));
        speed->setEnabled(id==MediaFormats::H264 || id==MediaFormats::Hevc || id==MediaFormats::Vp8 || id==MediaFormats::Vp9 || id==MediaFormats::Av1);
        auto const* container=MediaFormats::video(movieKind);
        audio->setEnabled(container && !container->audioEncoder.isEmpty() && !container->audioEncoder.startsWith(QLatin1String("pcm_")) && container->audioEncoder!=QLatin1String("flac"));
        transparent->setEnabled(container && container->alphaCodecs.contains(id));
    };
    connect(codec, &QComboBox::currentIndexChanged, &dialog, codecChanged);
    codecChanged();
    form->addRow(tr("From frame"), first);
    form->addRow(tr("To frame"), last);
    form->addRow(tr("Size"), size);
    form->addRow(tr("Width:"), custom);
    form->addRow(tr("Height:"), customHeight);
    form->addRow(evenNote);
    form->addRow(tr("Quality"), quality);
    form->addRow(tr("Codec"), codec);
    form->addRow(transparent);
    form->addRow(tr("Timecode"), timecode);
    form->addRow(tr("Background"), background);
    form->addRow(tr("Encoding"), speed);
    form->addRow(tr("Sound"), audio);
    // Colour management on: the colour space the frames are put in for the movie.
    Scene const& managed = m_document->scene();
    QComboBox* const space = ColourSpaceBox::make(&dialog, QStringLiteral("MovieColourSpace"), {}, tr("Scene Working Colour Space"));
    space->setEnabled(managed.colourManaged);
    if (!managed.colourManaged)
        space->setItemText(0, tr("No Colour Space Management"));
    space->setToolTip(tr("The colour space the movie's frames are put in (most players take sRGB or Rec.709)."));
    form->addRow(tr("Colour Space"), space);
    QDialogButtonBox* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    MovieChoices choices;
    choices.first = first->value() - 1;
    choices.last = last->value() - 1;
    choices.percent = size->currentData().toInt();
    if (choices.percent == 0)
        choices.percent = std::clamp(int(std::lround(custom->value() * 100.0 / std::max(1, m_document->scene().width))), 1, 1000);
    choices.quality = quality->currentData().toInt();
    choices.codec = codec->currentData().toInt();
    choices.speed = speed->currentData().toInt();
    choices.audioKbps = audio->currentData().toInt();
    choices.transparentBackground = transparent->isEnabled() && transparent->isChecked();
    choices.timecode = timecode->currentIndex() == 1 || timecode->currentIndex() == 3;
    choices.frameNumber = timecode->currentIndex() >= 2;
    choices.background = background->property("colour").value<QColor>();
    if (choices.background.isValid())
        settings().setValue(QStringLiteral("prefs/exportVideoBackground"), choices.background.name());
    if (size->currentData().toInt() == 0) {
        choices.width = custom->value();
        choices.height = customHeight->value();
    }
    choices.colourSpace = ColourSpaceBox::chosen(space);
    exportMovieTo(path, &choices);
}

void MainWindow::exportMovieTo(QString const& path, MovieChoices const* choices)
{
    stop();
    Scene const scene = m_document->scene();
    MovieExport::Options options;
    if (choices) {
        options.first = choices->first;
        options.last = choices->last;
        options.scale = choices->percent / 100.0;
        options.quality = choices->quality;
        options.codec = choices->codec;
        options.speed = choices->speed;
        options.audioKbps = choices->audioKbps;
        options.transparentBackground = choices->transparentBackground;
        options.timecode = choices->timecode;
        options.frameNumber = choices->frameNumber;
        options.background = choices->background;
        if (choices->width > 0 && choices->height > 0)
            options.size = QSize(choices->width, choices->height);
    }
    options.timecodeFont = settings().value(QStringLiteral("prefs/timecodeFont"), QStringLiteral("Arial")).toString();
    options.timecodeColour = settings().value(QStringLiteral("prefs/timecodeColour"), QColor(Qt::white)).value<QColor>();
    options.timecodeBackground = settings().value(QStringLiteral("prefs/timecodeBackground"), QColor(0, 0, 0, 170)).value<QColor>();
    options.timecodeHeight = settings().value(QStringLiteral("prefs/timecodeHeight"), 4).toInt();
    options.timecodePosition = settings().value(QStringLiteral("prefs/timecodePosition"), 4).toInt();
    options.colourSpace = scene.outputSpace(choices ? choices->colourSpace : QString(), QString());
    QProgressDialog progress(tr("Exporting movie..."), tr("Stop"), 0, scene.frameCount(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    QString error;
    bool const ok = MovieExport::write(scene, path, [&progress](int f) {
        progress.setValue(f);
        QApplication::processEvents();
        return !progress.wasCanceled();
    }, &error, options);
    progress.setValue(scene.frameCount());
    if (ok)
        statusBar()->showMessage(tr("Exported %1").arg(QDir::toNativeSeparators(path)), 6000);
    else if (!progress.wasCanceled())
        QMessageBox::critical(this, tr("Eclipse"), tr("The movie could not be written.\n%1").arg(error));
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (hasSceneTextEditor()) {
        event->ignore();
        warnAboutClosingWithText(*this);
        return;
    }
    if (!onActionLeaveTemplateEdit() || !confirmDiscard()) {
        event->ignore();
        return;
    }
    bool const previewing = bool(m_workspacePreview);
    bool const priorLayoutChanged = previewing && workspaceChanged();
    QByteArray const settled = previewing ? m_workspacePreview->settledLayout : QByteArray();
    QByteArray const geometry = m_workspacePreview
        ? QByteArray::fromBase64(m_workspacePreview->state["geometry"].toString().toLatin1()) : QByteArray();
    if (!restoreWorkspacePreview()) {
        event->ignore();
        return;
    }
    leaveDatabaseScene();
    if (!m_autoSaveWorkspace && m_persistWorkspaces && (previewing ? priorLayoutChanged : workspaceChanged())) {
        QMessageBox::StandardButton const answer
            = QMessageBox::question(this, tr("Eclipse"), tr("Some workspace have been changed. Do you wish to save them?"),
                                    QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel) {
            event->ignore();
            return;
        }
        if (answer == QMessageBox::Yes)
            saveCurrentWorkspace(true, settled);
    }
    QSettings s = settings();
    s.setValue(QStringLiteral("window/geometry"), geometry.isEmpty() ? saveGeometry() : geometry);
    s.setValue(QStringLiteral("window/workspace"), m_workspace);
    saveCurrentWorkspace(false, settled);
    event->accept();
}
