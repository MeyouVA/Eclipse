// Eclipse - the main window: lip-sync - detecting, correcting, mapping onto a layer of mouths.
#include "animation/ui/window/MainWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSettings>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "actions/manager/ActionManager.h"
#include "actions/dialogs/ShortcutsDialog.h"
#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/io/MovieExport.h"
#include "animation/ui/panels/SubstitutionPanel.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "animation/ui/window/WelcomeDialog.h"
#include "animation/ui/panels/LibraryView.h"
#include "animation/ui/views/LipSyncView.h"
#include "animation/ui/views/SoundEditor.h"
#include "animation/ui/timeline/Timeline.h"
#include "audio/lipsync/LipSync.h"

#include "animation/ui/window/MainWindowPrivate.h"
#include <QSettings>
#include <QStatusBar>

int MainWindow::lipSyncLead() const
{
    // (Preferences: how many frames early the mouth shapes are shown.)
    return std::clamp(QSettings(QStringLiteral("Eclipse"), QStringLiteral("Eclipse")).value(QStringLiteral("prefs/lipSyncLead"), 0).toInt(), 0, 4);
}

int MainWindow::detectLipSync(int soundLayer)
{
    Scene const& scene = m_document->scene();
    if (soundLayer < 0 || soundLayer >= scene.layers.size() || scene.layers[soundLayer].kind != Layer::Sound)
        return -1;
    std::shared_ptr<SoundData> const sound = Sound::track(scene.layers[soundLayer], scene.fps);
    if (!sound)
        return -1;
    QString shapes = LipSync::lead(LipSync::detect(sound->samples, SoundData::kRate, scene.fps), lipSyncLead());
    // No more of it than the scene has frames for.
    shapes.truncate(std::max(0, scene.frameCount() - scene.layers[soundLayer].soundStart));
    m_document->setLipSync(soundLayer, shapes, tr("Auto Lip-Sync Detection"));
    return int(shapes.size());
}

int MainWindow::lipSyncFromWords(int soundLayer, QString const& words)
{
    Scene const& scene = m_document->scene();
    if (soundLayer < 0 || soundLayer >= scene.layers.size() || scene.layers[soundLayer].kind != Layer::Sound)
        return -1;
    std::shared_ptr<SoundData> const sound = Sound::track(scene.layers[soundLayer], scene.fps);
    if (!sound)
        return -1;
    // Where the speech is, from the sound; what is said there, from the words.
    QString shapes = LipSync::lead(LipSync::fromText(words, LipSync::detect(sound->samples, SoundData::kRate, scene.fps)), lipSyncLead());
    shapes.truncate(std::max(0, scene.frameCount() - scene.layers[soundLayer].soundStart));
    m_document->setLipSync(soundLayer, shapes, tr("Lip-Sync from Words"));
    return int(shapes.size());
}

void MainWindow::onActionLipSyncFromWords()
{
    int const sound = LipSyncView::soundLayerFor(m_document->scene(), layer());
    if (sound < 0) {
        statusBar()->showMessage(tr("Lip-sync is for a sound: import one first (File > Import > Sound)."), 7000);
        return;
    }
    Layer const& soundLayer = m_document->scene().layers[sound];
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("LipSyncWordsDialog"));
    dialog.setWindowTitle(tr("Lip-Sync from Words: %1").arg(soundLayer.name));
    QPlainTextEdit* const text = new QPlainTextEdit(&dialog);
    text->setObjectName(QStringLiteral("LipSyncWords"));
    text->setPlaceholderText(tr("Type what is said in the sound, word for word."));
    // What was typed for this sound before.
    QSettings settings(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
    QString const key = QStringLiteral("lipsyncWords/") + QString::fromLatin1(soundLayer.soundFile.toUtf8().toBase64(QByteArray::Base64UrlEncoding));
    text->setPlainText(settings.value(key).toString());
    QDialogButtonBox* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QVBoxLayout* const layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("The words are spread over the stretches of speech the sound has, each sound of a word as long as the others.\n"
                                    "Correct what is off in the Lip-Sync view, then use Map Lip-Sync."), &dialog));
    layout->addWidget(text);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted || text->toPlainText().trimmed().isEmpty())
        return;
    settings.setValue(key, text->toPlainText());
    QApplication::setOverrideCursor(Qt::WaitCursor);
    int const frames = lipSyncFromWords(sound, text->toPlainText());
    QApplication::restoreOverrideCursor();
    if (frames < 0) {
        statusBar()->showMessage(tr("The sound file of %1 could not be read.").arg(m_document->scene().layers[sound].name), 7000);
        return;
    }
    if (QDockWidget* const dock = dockOf("LipSyncDock"))
        showView(dock);
}

void MainWindow::onActionAutoLipSync()
{
    // Several sound layers selected in the Timeline: each of them, as one step.
    QVector<int> sounds;
    for (int l : m_timeline->selectedLayers())
        if (l >= 0 && l < m_document->scene().layers.size() && m_document->scene().layers[l].kind == Layer::Sound)
            sounds.push_back(l);
    if (sounds.size() > 1) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_document->beginMacro(tr("Auto Lip-Sync Detection"));
        int done = 0;
        for (int l : std::as_const(sounds))
            done += detectLipSync(l) >= 0 ? 1 : 0;
        m_document->endMacro();
        QApplication::restoreOverrideCursor();
        statusBar()->showMessage(tr("Mouth shapes found for %1 of %2 sound layers. Correct them in the Lip-Sync view, then use Map Lip-Sync on each.")
                                     .arg(done).arg(sounds.size()), 10000);
        if (QDockWidget* const dock = dockOf("LipSyncDock"))
            showView(dock);
        return;
    }
    autoLipSyncFor(LipSyncView::soundLayerFor(m_document->scene(), layer()));
}

void MainWindow::autoLipSyncFor(int sound)
{
    if (sound < 0) {
        statusBar()->showMessage(tr("Lip-sync is for a sound: import one first (File > Import > Sound)."), 7000);
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    int const frames = detectLipSync(sound);
    QApplication::restoreOverrideCursor();
    if (frames < 0) {
        statusBar()->showMessage(tr("The sound file of %1 could not be read.").arg(m_document->scene().layers[sound].name), 7000);
        return;
    }
    statusBar()->showMessage(tr("%1: a mouth shape for each of %2 frames. Correct them in the Lip-Sync view, then use Map Lip-Sync to put the mouths on a layer.")
                                 .arg(m_document->scene().layers[sound].name).arg(frames), 10000);
    if (QDockWidget* const dock = dockOf("LipSyncDock"))
        showView(dock);
}

void MainWindow::onActionClearLipSync()
{
    int const sound = LipSyncView::soundLayerFor(m_document->scene(), layer());
    if (sound < 0 || m_document->scene().layers[sound].lipsync.isEmpty()) {
        statusBar()->showMessage(tr("There is no lip-sync to clear."), 5000);
        return;
    }
    m_document->setLipSync(sound, QString(), tr("Clear Lip-Sync"));
}

void MainWindow::onActionMouthShape(QString const& shape)
{
    setMouthShapeFor(LipSyncView::soundLayerFor(m_document->scene(), layer()), shape);
}

void MainWindow::setMouthShapeFor(int sound, QString const& shape)
{
    if (sound < 0 || shape.isEmpty()) {
        statusBar()->showMessage(tr("Lip-sync is for a sound: import one first (File > Import > Sound)."), 7000);
        return;
    }
    if (frame() < m_document->scene().layers[sound].soundStart) {
        statusBar()->showMessage(tr("The sound has not started yet on this frame."), 5000);
        return;
    }
    m_document->setMouth(sound, frame(), shape.at(0));
}

void MainWindow::onActionMapLipSync()
{
    // Several sound layers with lip-sync selected in the Timeline: each is mapped in turn (a window for each), as one step.
    QVector<int> sounds;
    for (int l : m_timeline->selectedLayers())
        if (l >= 0 && l < m_document->scene().layers.size() && m_document->scene().layers[l].kind == Layer::Sound
            && !m_document->scene().layers[l].lipsync.isEmpty())
            sounds.push_back(l);
    if (sounds.size() > 1) {
        m_document->beginMacro(tr("Map Lip-Sync"));
        int mapped = 0;
        for (int l : std::as_const(sounds))
            mapped += mapLipSyncFor(l) ? 1 : 0;
        m_document->endMacro();
        statusBar()->showMessage(tr("%1 of %2 sound layers mapped.").arg(mapped).arg(sounds.size()), 7000);
        return;
    }
    mapLipSyncFor(LipSyncView::soundLayerFor(m_document->scene(), layer()));
}

bool MainWindow::mapLipSyncFor(int sound, SoundEditor* editor)
{
    Scene const& scene = m_document->scene();
    if (sound < 0 || sound >= scene.layers.size() || scene.layers[sound].kind != Layer::Sound || scene.layers[sound].lipsync.isEmpty()) {
        statusBar()->showMessage(tr("There is no lip-sync to map yet: use Auto Lip-Sync Detection on a sound layer first."), 8000);
        return false;
    }
    // The layers that have drawings to be mouths.
    QVector<int> layers;
    for (int l = int(scene.layers.size()) - 1; l >= 0; --l)
        if (scene.layers[l].holdsDrawings() && !scene.layers[l].drawings.isEmpty())
            layers.push_back(l);
    if (layers.isEmpty()) {
        statusBar()->showMessage(tr("Draw the mouths first: a drawing layer with one drawing for each shape."), 8000);
        return false;
    }
    QPointer<SoundEditor> const owner(editor);
    bool bindingChanged = false;
    QString const sourceCues = editor ? scene.layers[sound].lipsync : QString();
    int const sourceStart = scene.layers[sound].soundStart;
    int const frameCount = scene.frameCount();
    QVector<quint64> shownDrawings;
    QDialog dialog(this);
    if (editor)
        connect(editor, &SoundEditor::bindingChanged, &dialog, [&] { bindingChanged = true; });
    dialog.setObjectName(QStringLiteral("MapLipSyncDialog"));
    dialog.setWindowTitle(tr("Map Lip-Sync: %1").arg(scene.layers[sound].name));
    QFormLayout* const form = new QFormLayout(&dialog);
    QComboBox* const target = new QComboBox(&dialog);
    target->setObjectName(QStringLiteral("LipSyncTarget"));
    for (int l : std::as_const(layers))
        target->addItem(scene.layers[l].name, scene.layers[l].id);
    // The current layer, when it can be the one.
    if (layers.contains(layer()))
        target->setCurrentIndex(int(layers.indexOf(layer())));
    form->addRow(tr("Mouths on layer"), target);
    QVector<QComboBox*> choices;
    for (int i = 0; i < LipSync::kShapeCount; ++i) {
        QChar const shape = QLatin1Char(LipSync::kShapes[i]);
        QComboBox* const choice = new QComboBox(&dialog);
        choice->setObjectName(QStringLiteral("LipSyncDrawing") + shape);
        QLabel* const label = new QLabel(&dialog);
        label->setPixmap(LipSyncView::mouthIcon(shape, 34).pixmap(34, 34));
        label->setToolTip(LipSync::describe(shape));
        QHBoxLayout* const row = new QHBoxLayout;
        row->addWidget(label);
        row->addWidget(new QLabel(LipSync::describe(shape), &dialog), 1);
        row->addWidget(choice);
        form->addRow(row);
        choices.push_back(choice);
    }
    // The drawings of the layer chosen: one named after the shape; failing that the first for A, the second for B, and so on.
    auto fill = [&] {
        int const l = m_document->scene().layerIndex(target->currentData().toInt());
        int const count = l >= 0 ? int(m_document->scene().layers[l].drawings.size()) : 0;
        if (editor) {
            shownDrawings.clear();
            for (int d = 0; d < count; ++d)
                shownDrawings.push_back(m_document->scene().layers[l].drawings[d].editIdentity);
        }
        for (int i = 0; i < choices.size(); ++i) {
            choices[i]->clear();
            choices[i]->addItem(tr("(leave as it is)"), -1);
            // A drawing named after the mouth shape ("A", "B" ...) is the one for it.
            int named = -1;
            for (int d = 0; d < count; ++d) {
                QString const label = m_document->scene().layers[l].drawingLabel(d);
                choices[i]->addItem(tr("Drawing %1").arg(label), d);
                if (named < 0 && label.compare(QString(QLatin1Char(LipSync::kShapes[i])), Qt::CaseInsensitive) == 0)
                    named = d;
            }
            choices[i]->setCurrentIndex(named >= 0 ? named + 1 : i < count ? i + 1 : 0);
        }
    };
    fill();
    connect(target, &QComboBox::currentIndexChanged, &dialog, fill);
    QDialogButtonBox* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    QVector<int> drawingFor;
    for (QComboBox* const choice : std::as_const(choices))
        drawingFor.push_back(choice->currentData().toInt());
    int const to = scene.layerIndex(target->currentData().toInt());
    if (editor) {
        sound = owner && !bindingChanged ? owner->layer() : -1;
        bool const sameSound = sound >= 0 && scene.layers[sound].lipsync == sourceCues
            && scene.layers[sound].soundStart == sourceStart && scene.frameCount() == frameCount;
        bool const sameDrawings = to >= 0 && scene.layers[to].holdsDrawings()
            && std::equal(scene.layers[to].drawings.cbegin(), scene.layers[to].drawings.cend(),
                shownDrawings.cbegin(), shownDrawings.cend(), [](Drawing const& drawing, quint64 id) { return drawing.editIdentity == id; });
        if (!sameSound || !sameDrawings) {
            statusBar()->showMessage(tr("The sound or mouth drawings changed. Open Map again."), 8000);
            return false;
        }
    }
    if (!m_document->mapLipSync(sound, to, drawingFor)) {
        statusBar()->showMessage(tr("No shape was given a drawing: nothing was mapped."), 6000);
        return false;
    }
    statusBar()->showMessage(tr("The mouths of %1 follow the sound of %2.").arg(m_document->scene().layers[to].name, m_document->scene().layers[sound].name), 7000);
    return true;
}

void MainWindow::playFrameSound(int frame)
{
    if (m_scrubMix.isEmpty())
        m_scrubMix = Sound::mix(m_document->scene());
    double const fps = std::max(m_document->scene().fps, 1.0);
    qint64 const elapsed=m_scrubClock.isValid()?m_scrubClock.elapsed():1000;
    if(m_scrub && m_analogScrub && m_scrubFrame>=0 && m_scrubFrame!=frame && elapsed>0 && elapsed<250 && !m_scrubMix.isEmpty()) {
        double const velocity=std::clamp((frame-m_scrubFrame)*1000.0/(fps*elapsed)*m_scrubResponse/5.0,-8.0,8.0);
        double const blend=1-std::exp(-double(elapsed)/(m_scrubDamping*5+1));
        if(m_scrubVelocity*velocity<0) m_scrubVelocity=0;
        m_scrubVelocity+=(velocity-m_scrubVelocity)*blend;
        int const count=int(std::clamp<qint64>(elapsed,10,100)*SoundData::kRate/1000);
        double const first=m_scrubFrame/fps*SoundData::kRate;
        auto const audio=Sound::scrub(m_scrubMix,first,first+m_scrubVelocity*count,count);
        m_player.play(audio,0);
    } else {
        m_scrubVelocity=0;
    if (!m_scrubMix.isEmpty())
        m_player.play(m_scrubMix, qint64(frame / fps * SoundData::kRate), qint64(SoundData::kRate / fps));
    }
    m_scrubFrame=frame; m_scrubClock.restart();
}
