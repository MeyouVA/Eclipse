// Eclipse - the main window: how it is put together and how its parts are wired to each other.
#include "animation/ui/window/MainWindow.h"
#include "animation/ui/window/ElidedLabel.h"
#include "animation/ui/window/WorkAreaPopup.h"
#include "model/geometry/Deform.h"

#include <QApplication>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>

#include <algorithm>

#include "actions/manager/ActionManager.h"
#include "actions/dialogs/ShortcutsDialog.h"
#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include "canvas/Canvas.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/io/MovieExport.h"
#include "animation/ui/views/NodeView.h"
#include "animation/ui/views/NodeLibraryView.h"
#include "animation/ui/panels/ColourEditor.h"
#include "animation/ui/panels/PalettePanel.h"
#include "animation/ui/panels/SubstitutionPanel.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "animation/ui/timeline/FunctionView.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/views/DepthView.h"
#include "animation/ui/views/LipSyncView.h"
#include "animation/ui/views/PerspectiveView.h"

#include "animation/ui/window/MainWindowPrivate.h"
#include <QComboBox>
#include <QLabel>
#include <QSlider>
#include <QSpinBox>

MainWindow::~MainWindow()
{
    disconnect(qApp, nullptr, this, nullptr);
    qApp->removeEventFilter(this);
    if (m_actions)
        m_actions->setActiveView(nullptr);
    for (QObject* const child : findChildren<QObject*>())
        child->blockSignals(true);
    // The list of things to undo is emptied as the document goes, and says so: no one is to hear it.
    if (m_document)
        m_document->undoStack()->blockSignals(true);
    // Layer Properties disconnects from the canvas and document before they are destroyed.
    delete m_layerPanel;
    m_layerPanel = nullptr;
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent)
{
    m_actions = new ActionManager(this);
    QString error;
    if (!m_actions->load(ActionManager::defaultDirectory(), &error))
        QMessageBox::critical(nullptr, tr("Eclipse"), tr("The menus could not be loaded.\n%1").arg(error));

    m_document = new Document(this);
    createViews();
    refreshPresetShortcuts();
    createCollapseArrows();
    if (centralWidget())
        centralWidget()->installEventFilter(this);

    m_actions->registerResponder(QStringLiteral("window"), this);
    m_actions->registerResponder(QStringLiteral("camera"), m_canvas);
    m_actions->registerResponder(QStringLiteral("timelineView"), m_timeline);
    m_actions->registerResponder(QStringLiteral("paletteView"), m_palette);
    m_actions->registerResponder(QStringLiteral("xsheetView"), m_xsheet);
    m_actions->registerResponder(QStringLiteral("nodeView"), m_nodeView);
    if (NodeLibraryView* const library = findChild<NodeLibraryView*>(QStringLiteral("NodeLibraryView"))) {
        m_actions->registerResponder(QStringLiteral("nodeLibrary"), library);
        library->setSharedMenu([this](QWidget* parent) { return m_actions->createMenu(QStringLiteral("menu.nodeLibrary"), parent); });
    }
    if (FunctionView* const function = findChild<FunctionView*>(QStringLiteral("FunctionView")))
        m_actions->registerResponder(QStringLiteral("functionView"), function);
    m_actions->populateMenuBar(QStringLiteral("menu.main"), menuBar());
    createToolbars();
    m_actions->installShortcuts(this);
    if (FunctionView* const function = findChild<FunctionView*>(QStringLiteral("FunctionView")))
        function->setActions(m_actions);
    connectXsheetToggles();
    connectFunctionColumns();

    // Right-click menus of the views.
    m_canvas->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_canvas, &QWidget::customContextMenuRequested, this, [this](QPoint const& pos) {
        if (QMenu* const menu = m_actions->createMenu(QStringLiteral("menu.cameraView"), this)) {
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(m_canvas->mapToGlobal(pos));
        }
    });
    connect(m_timeline, &Timeline::contextMenuRequested, this, [this](QPoint const& globalPos) {
        if (QMenu* const menu = m_actions->createMenu(QStringLiteral("menu.timeline"), this)) {
            QAction* const playback = m_actions->action(QStringLiteral("PlayToggle"));
            auto const canUseSpan = [this, playback] {
                return !(playback && playback->isChecked()) && !m_playTimer.isActive() && m_timeline->hasContiguousDrawingCellSpan();
            };
            if (canUseSpan()) {
                auto* const action = new QAction(tr("Set Playback Range to Selected Cells"), menu);
                action->setObjectName(QStringLiteral("SetPlaybackRangeToSelectedCells"));
                menu->insertAction(menu->insertSeparator(menu->actions().value(0)), action);

                auto const refresh = [action, canUseSpan] { action->setEnabled(canUseSpan()); };
                connect(m_timeline, &Timeline::selectionChanged, action, refresh);
                connect(m_document, &Document::changed, action, refresh);
                if (playback)
                    connect(playback, &QAction::toggled, action, refresh);
                connect(action, &QAction::triggered, this, [this, canUseSpan] {
                    if (canUseSpan())
                        setPlayRange(m_timeline->selectionFirstFrame(), m_timeline->selectionLastFrame());
                });
            }
            work_area_popup::fitToWorkArea(*menu, globalPos, QStringLiteral("TimelineContextPopup"));
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(globalPos);
        }
    });

    connect(m_timeline, &Timeline::rulerMenuRequested, this, [this](QPoint const& globalPos) {
        if (QMenu* const menu = m_actions->createMenu(QStringLiteral("menu.timelineRuler"), this)) {
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(globalPos);
        }
    });
    connect(m_timeline, &Timeline::currentCellChanged, m_canvas, &Canvas::setCurrentCell);
    connect(m_timeline, &Timeline::message, this, [this](QString const& text) { statusBar()->showMessage(text, 6000); });
    rememberToggles();
    // Paste in the Timeline or the Xsheet with artwork copied last: into the drawing at the current cell.
    connect(m_timeline, &Timeline::pasteArtwork, m_canvas, &Canvas::paste);
    connect(m_xsheet, &Xsheet::pasteArtwork, m_canvas, &Canvas::paste);
    // The timeline holds the current cell; the other views follow it and ask it to change.
    connect(m_timeline, &Timeline::currentCellChanged, m_xsheet, [this](int layer, int frame) {
        if (!m_playAdvancing)
            m_xsheet->setCurrentCell(layer, frame);
        else if (!m_playTimer.isActive() || m_xsheet->property("playbackEnabled").toBool())
            m_xsheet->followPlaybackCell(layer, frame);
    });
    connect(m_timeline, &Timeline::currentCellChanged, m_layerPanel, &LayerPanel::setCurrentCell);
    // The Colour view: the layer worked on (for its element palettes and overrides), and its menus.
    connect(m_timeline, &Timeline::currentCellChanged, m_palette, [this](int layer, int) { m_palette->setCurrentLayer(layer); });
    m_palette->setSelectedLayers([this] { return m_timeline->selectedLayers(); });
    connect(m_palette, &PalettePanel::colourEditorWanted, this, &MainWindow::showColourEditor);
    connect(m_palette, &PalettePanel::currentSwatchChanged, this, [this](int id) {
        if (m_colourEditor && m_colourEditor->swatch() != id)
            m_colourEditor->setSwatch(id);
    });
    connect(m_palette, &PalettePanel::menuWanted, this, [this](QString const& id, QPoint const& globalPos) {
        if (QMenu* const menu = m_actions->createMenu(id, this)) {
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(globalPos);
        }
    });
    connect(m_canvas, &Canvas::animateChanged, m_layerPanel, &LayerPanel::setAnimate);
    m_layerPanel->setCanvas(m_canvas);
    connect(m_timeline, &Timeline::currentCellChanged, m_substitution, &SubstitutionPanel::setCurrentCell);
    connect(m_xsheet, &Xsheet::cellPicked, m_timeline, &Timeline::setCurrentCell);
    connect(m_timeline, &Timeline::currentCellChanged, m_nodeView, &NodeView::setCurrentCell);
    connect(m_nodeView, &NodeView::layerPicked, this, [this](int l) { m_timeline->setCurrentCell(l, frame()); });
    // The layers picked in the Node View are picked in the Timeline too.
    connect(m_nodeView, &NodeView::layersPicked, this, [this](QVector<int> const& layers) {
        if (layers.isEmpty())
            return;
        if (!layers.contains(layer()))
            m_timeline->setCurrentCell(layers.first(), frame());
        m_timeline->setExtraLayers(layers);
    });
    connect(m_nodeView, &NodeView::statusMessage, this, [this](QString const& text) { statusBar()->showMessage(text, 6000); });
    connect(m_nodeView, &NodeView::recalculateRequested, this, [this](bool) { onActionRecalculateAll(); });
    m_nodeView->setSharedMenu([this](QWidget* parent) {
        syncNodeViewChecks();
        return m_actions->createMenu(QStringLiteral("menu.nodeView"), parent);
    });
    m_nodeView->setShortcutLookup([this](QString const& id) {
        for (ActionManager::Shortcut const& s : m_actions->shortcuts())
            if (s.id == id)
                return s.key;
        return QKeySequence();
    });
    connect(m_nodeView, &NodeView::renameRequested, this, &MainWindow::renameLayer);
    connect(m_nodeView, &NodeView::editRequested, this, [this](int layer) {
        m_timeline->setCurrentCell(layer, frame());
        onActionShowLayerProperties();
    });
    connect(m_nodeView, &NodeView::contextMenuRequested, this, [this](QPoint const& globalPos) {
        syncNodeViewChecks();
        if (QMenu* const menu = m_actions->createMenu(QStringLiteral("menu.nodeView"), this)) {
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(globalPos);
        }
    });
    connect(m_xsheet, &Xsheet::contextMenuRequested, this, [this](QPoint const& globalPos) {
        if (QMenu* const menu = m_actions->createMenu(QStringLiteral("menu.xsheetPopup"), this)) {
            if (QAction* const clear = m_actions->action(QStringLiteral("ClearExposure"));
                m_playTimer.isActive() && clear && menu->actions().contains(clear)) {
                // Clear Exposure normally follows the Timeline, even if the Xsheet is frozen.
                // Only this menu's confirmation belongs to the selection the user opened it on.
                auto const sameTarget = [this] {
                    auto sheetLayers = m_xsheet->selectedLayers();
                    auto timelineLayers = m_timeline->selectedLayers();
                    std::sort(sheetLayers.begin(), sheetLayers.end());
                    std::sort(timelineLayers.begin(), timelineLayers.end());
                    return sheetLayers == timelineLayers
                        && m_xsheet->selectionFirstFrame() == m_timeline->selectionFirstFrame()
                        && m_xsheet->selectionLastFrame() == m_timeline->selectionLastFrame();
                };
                QString text = clear->text();
                if (clear->isShortcutVisibleInContextMenu() && !clear->shortcut().isEmpty())
                    text += u'\t' + clear->shortcut().toString(QKeySequence::NativeText);
                auto* const localClear = new QAction(clear->icon(), text, menu);
                localClear->setObjectName(clear->objectName());
                localClear->setIconVisibleInMenu(clear->isIconVisibleInMenu());
                localClear->setToolTip(clear->toolTip());
                localClear->setStatusTip(clear->statusTip());
                auto const updateEnabled = [clear, localClear] { localClear->setEnabled(clear->isEnabled()); };
                updateEnabled();
                connect(clear, &QAction::changed, localClear, updateEnabled);
                menu->insertAction(clear, localClear);
                menu->removeAction(clear);

                localClear->setData(sameTarget());
                auto const expire = [localClear] { localClear->setData(false); };
                connect(m_timeline, &Timeline::currentCellChanged, localClear, expire);
                connect(m_timeline, &Timeline::selectionChanged, localClear, expire);
                connect(m_xsheet, &Xsheet::selectionChanged, localClear, expire);
                connect(m_document, &Document::changed, localClear, expire);
                connect(localClear, &QAction::triggered, this, [this, clear, localClear, sameTarget] {
                    if (!localClear->data().toBool() || !sameTarget()) {
                        statusBar()->showMessage(m_playTimer.isActive()
                            ? tr("Exposure was not cleared. Pause playback and reopen the Xsheet menu on the cells you want to clear.")
                            : tr("Exposure was not cleared. Reopen the Xsheet menu on the cells you want to clear."), 4500);
                        return;
                    }
                    if (clear->isEnabled())
                        clear->trigger();
                });
            }
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(globalPos);
        }
    });
    connect(m_timeline, &Timeline::currentCellChanged, this, [this](int, int frame) {
        QSignalBlocker const block(m_frameBox), jog(m_jog);
        m_frameBox->setValue(frame + 1);
        m_jog->setValue(frame);
        if(m_playTimer.isActive() && !m_playAdvancing) {
            if(frame<m_playStart || frame>playStop()) stop();
            else { m_player.stop(); startPlayingFrom(frame); }
        }
        updateStatus();
        // Sound scrubbing: the sound of the frame gone to, when it is not playing.
        if (m_scrub && !m_playTimer.isActive())
            playFrameSound(frame);
    });
    connect(m_document, &Document::changed, this, [this] { stop(); m_scrubMix.clear(); m_scrubFrame=-1; m_scrubClock.invalidate(); });
    connect(m_document, &Document::changed, this, &MainWindow::syncReferences);
    connect(m_timeline, &Timeline::addLayerMenuRequested, this, [this](QPoint const& globalPos) {
        QMenu menu(this);
        for (char const* id : {"InsertDrawing", "InsertPeg", "InsertCamera", "InsertColourCard", "InsertGroup", "InsertBone", "InsertQuadmap", "ImportSound"})
            if (QAction* const a = m_actions->action(QLatin1String(id)))
                menu.addAction(a);
        menu.exec(globalPos);
    });
    connect(m_timeline, &Timeline::deleteLayerRequested, this, &MainWindow::onActionDeleteLayer);
    connect(m_timeline, &Timeline::addPegRequested, this, &MainWindow::onActionAddPeg);
    connect(m_timeline, &Timeline::trackColourRequested, this, &MainWindow::pickTrackColour);
    connect(m_timeline, &Timeline::renameLayerRequested, this, &MainWindow::renameLayer);
    connect(m_canvas, &Canvas::layerPicked, this, [this](int l) { m_timeline->setCurrentCell(l, frame()); });
    connect(m_canvas, &Canvas::showControlChanged, this, [this](bool on) { m_actions->setChecked(QStringLiteral("ShowControl"), on); });
    connect(m_canvas, &Canvas::selectionChanged, this, &MainWindow::updateActionStates);
    connect(m_canvas, &Canvas::toolChanged, this, &MainWindow::updateActionStates);
    connect(m_timeline, &Timeline::currentCellChanged, this, &MainWindow::updateActionStates);
    connect(m_timeline, &Timeline::selectionChanged, this, &MainWindow::updateActionStates);
    connect(m_document, &Document::changed, this, &MainWindow::updateActionStates);
    if (QAction* const clearSolo = m_actions->action(QStringLiteral("ClearAllSoloMarks"))) {
        auto const refresh = [this, clearSolo] {
            auto const& layers = m_document->scene().layers;
            clearSolo->setEnabled(std::any_of(layers.cbegin(), layers.cend(), [](Layer const& layer) { return layer.solo; }));
        };
        connect(m_document, &Document::changed, clearSolo, refresh);
        refresh();
    }
    // Another scene in hand (a symbol gone into or out of, by undo as well): nothing of the old one stays picked.
    connect(m_document, &Document::levelChanged, this, [this] {
        if (m_playTimer.isActive())
            stop();
        m_canvas->clearSelection();
        m_canvas->pickControlPoint(-1, -1);
        m_timeline->clearRange();
        Scene const& scene = m_document->scene();
        m_timeline->setCurrentCell(std::clamp(layer(), 0, std::max(0, int(scene.layers.size()) - 1)), std::clamp(frame(), 0, std::max(0, scene.frameCount() - 1)));
        updateTitle();
        updateActionStates();
    });
    updateActionStates();
    connect(m_canvas, &Canvas::colourPicked, this, [this](int swatch, QColor const& colour) {
        Scene const& scene = m_document->scene();
        int id = scene.findSwatch(swatch) ? swatch : Scene::kNoSwatch;
        for (int i = 0; id == Scene::kNoSwatch && i < scene.palette.size(); ++i)
            if (scene.palette[i].color == colour)
                id = scene.palette[i].id;
        if (id == Scene::kNoSwatch)
            id = m_document->addSwatch(tr("Picked"), colour);
        m_palette->setCurrentSwatch(id);
        statusBar()->showMessage(tr("Colour: %1").arg(m_document->scene().findSwatch(id) ? m_document->scene().findSwatch(id)->name : colour.name()), 3000);
    });
    connect(m_canvas, &Canvas::toolChanged, this, [this](int tool) {
        static char const* const ids[] = {"ToolSelect", "ToolTransform", "ToolBrush",  "ToolEraser",    "ToolPaint",  "ToolHand",
                                          "ToolPencil", "ToolLine",      "ToolRectangle", "ToolEllipse", "ToolContourEditor",
                                          "ToolRigging", "ToolIK", "ToolDropper", "ToolZoom", "ToolPolyline",
                                          "ToolPaintUnpainted", "ToolRepaint", "ToolUnpaint", "ToolText", "ToolRotateView", "ToolCutter", "ToolStroke", "ToolCloseGap",
                                          "ToolEditGradient", "ToolReposition", "ToolStamp", "ToolPencilEditor", "ToolPerspective", "ToolInk", "ToolSmoothEditor", "ToolEnvelope", "ToolMorphing", "ToolRepaintBrush", "ToolSplineOffset", "ToolTurn3D", "ToolPencilRetouch", "ToolShiftTrace", "ToolDrawingPivot", "ToolStaticCamera"};
        m_actions->setChecked(QLatin1String(ids[tool]), true);
        if (QAction* const a = m_actions->action(QLatin1String(ids[tool]))) {
            m_toolName = a->text().remove(QLatin1Char('&'));
            if (statusBar()->currentMessage().isEmpty())
                m_messageLabel->setFullText(m_toolName);
        }
    });
    connect(m_document, &Document::changed, this, [this] {
        Scene const& scene = m_document->scene();
        QSignalBlocker const a(m_frameBox), b(m_startBox), c(m_stopBox), d(m_jog), e(m_fpsBox);
        m_frameBox->setMaximum(scene.frameCount());
        m_jog->setRange(0, scene.frameCount() - 1);
        m_jog->setValue(frame());
        // Playing stops at the end of the scene unless it was told to stop sooner.
        if (m_playStop >= scene.frameCount() - 1)
            m_playStop = -1;
        m_playStart = std::min(m_playStart, scene.frameCount() - 1);
        m_startBox->setMaximum(scene.frameCount());
        m_stopBox->setMaximum(scene.frameCount());
        m_startBox->setValue(m_playStart + 1);
        m_stopBox->setValue(playStop() + 1);
        m_fpsBox->setEditText(QString::number(scene.fps, 'g', 6));
        m_timeline->setPlayRange(m_playStart, m_playStop);
        updateStatus();
    });
    connect(m_document->undoStack(), &QUndoStack::cleanChanged, this, &MainWindow::updateTitle);
    connect(m_document->undoStack(), &QUndoStack::canUndoChanged, m_actions, [this](bool can) {
        if (QAction* const a = m_actions->action(QStringLiteral("EditUndo")))
            a->setEnabled(can);
    });
    connect(m_document->undoStack(), &QUndoStack::canRedoChanged, m_actions, [this](bool can) {
        if (QAction* const a = m_actions->action(QStringLiteral("EditRedo")))
            a->setEnabled(can);
    });
    connect(&m_playTimer, &QTimer::timeout, this, &MainWindow::advanceFrame);
    // Saving by itself (Edit > Preferences): a scene that has a file, has changed, and is not playing.
    connect(&m_autoSave, &QTimer::timeout, this, &MainWindow::autoSaveNow);
    m_playTimer.setTimerType(Qt::PreciseTimer);

    statusBar()->hide();
    m_toolName = tr("Brush");
    m_messageLabel->setFullText(m_toolName);
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](QString const& text) {
        m_messageLabel->setFullText(text.isEmpty() ? m_toolName : text);
        m_messageLabel->setStyleSheet(text.isEmpty() ? QString() : QStringLiteral("color: #e6e6e6;"));
    });

    resize(1280, 800);
    m_document->reset(Scene());
    updateTitle();

    connect(m_palette, &PalettePanel::currentSwatchChanged, m_canvas, &Canvas::setSwatch);
    connect(m_palette, &PalettePanel::currentSwatchChanged, this, [this] { updateStatus(); });
    // The colour in hand goes with the kind of tool: the brush's, the pencil's, the paint's.
    connect(m_canvas, &Canvas::toolChanged, m_palette, [this](int tool) {
        Canvas::Tool const t = Canvas::Tool(tool);
        m_palette->setToolKind(t == Canvas::Brush ? 0 : Canvas::isPaintTool(t) ? 2
                               : t == Canvas::Pencil || t == Canvas::Line || t == Canvas::Rectangle || t == Canvas::Ellipse || t == Canvas::Polyline ? 1 : -1);
    });
    // The onion skin's reach, shown on the ruler of the Timeline and dragged there.
    auto onionToRuler = [this] { m_timeline->setOnion(m_canvas->onionSkin(), m_canvas->onionPrevious(), m_canvas->onionNext()); };
    connect(m_canvas, &Canvas::onionChanged, this, onionToRuler);
    connect(m_timeline, &Timeline::onionRangeChanged, m_canvas, &Canvas::setOnionRange);
    onionToRuler();
    m_canvas->setSwatch(m_palette->currentSwatch());
    connect(m_canvas, &Canvas::message, this, [this](QString const& text) { statusBar()->showMessage(text, 6000); });

    applyBuiltinWorkspace(m_workspace);
    refreshWorkspaceBox();
}

int MainWindow::layer() const
{
    return m_timeline->currentLayer();
}

int MainWindow::frame() const
{
    return m_timeline->currentFrame();
}

void MainWindow::autoSaveNow()
{
    // These independent review dialogs do not save the open scene during their modal event loops.
    if (m_storyboardRangeBusy || m_reviewingTransformCycle || m_reviewingDrawingTakes || m_reviewingExposurePatterns
        || m_reviewingCameraContactSheet
        || m_path.isEmpty() || !m_document->unsaved() || m_playTimer.isActive())
        return;
    // Not in the middle of a stroke: once nothing has been done for a moment (Preferences); until then, tried again.
    if (m_lastInput.isValid() && m_lastInput.elapsed() < m_autoSaveQuiet * 1000) {
        QTimer::singleShot(m_autoSaveQuiet * 1000 - int(m_lastInput.elapsed()) + 50, this, [this] {
            if (m_autoSave.isActive())
                autoSaveNow();
        });
        return;
    }
    // (Asking first, when the preferences say so.)
    if (m_askAutoSave
        && QMessageBox::question(this, tr("Save"), tr("Save %1 now?").arg(QFileInfo(m_path).fileName()), QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
        return;
    saveTo(m_path);
}

void MainWindow::showColourEditor()
{
    // One editor, kept: it follows the colour in hand.
    if (!m_colourEditor) {
        m_colourEditor = new ColourEditor(m_document, this);
        m_colourEditor->setModal(false);
    }
    m_colourEditor->setSwatch(m_palette->currentSwatch());
    m_colourEditor->show();
    m_colourEditor->raise();
    m_colourEditor->activateWindow();
}
