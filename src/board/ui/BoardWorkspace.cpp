#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardLayers.h"
#include "board/ui/BoardLibrary.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardTimeline.h"
#include "board/ui/BoardCameraCanvas.h"
#include "canvas/ObjectsPanel.h"
#include "actions/manager/ActionManager.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollBar>
#include <QStatusBar>
#include <QStyleOption>
#include <QTabWidget>

#include <functional>
#include <memory>
#include <utility>

namespace {
bool reviewingElsewhere(QListView const& list)
{
    QModelIndex const current = list.currentIndex();
    QRegion const exposed = list.viewport()->visibleRegion();
    return list.isVisible() && current.isValid() && !exposed.isEmpty()
        && !exposed.intersects(list.visualRect(current));
}

// The right-aligned style can clip the scroll strip twice when its natural
// width exceeds the Inspector. Bound the native style rect before alignment,
// without changing the tab/page size hints or the fitting layout.
class BoardInspectorTabs final : public QTabWidget {
public:
    using QTabWidget::QTabWidget;

protected:
    void initStyleOption(QStyleOptionTabWidgetFrame* option) const override
    {
        QTabWidget::initStyleOption(option);
        if (option->tabBarSize.width() > option->rect.width())
            option->tabBarSize.setWidth(option->rect.width());
    }
};

class BoardPanelListKeys final : public QObject {
public:
    using QObject::QObject;

private:
    static bool canPage(QListView const& list)
    {
        if (list.viewMode() == QListView::ListMode)
            return true;
        if (list.flow() == QListView::LeftToRight && !list.isWrapping())
            return false;
        // Native thumbnail paging needs room for a whole card and another row step.
        int const card = list.sizeHintForRow(0);
        int const step = list.gridSize().height();
        return card > 0 && step > 0 && list.viewport()->height() >= card + step;
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() != QEvent::ShortcutOverride || watched != QApplication::focusWidget()
            || QApplication::activePopupWidget())
            return false;
        auto const& key = *static_cast<QKeyEvent const*>(event);
        if ((key.modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier)
            return false;
        auto const& list = *static_cast<QListView const*>(watched);
        if (!list.model() || list.model()->rowCount() == 0)
            return false;
        switch (key.key()) {
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
            if (!canPage(list))
                return false;
            break;
        case Qt::Key_Home:
        case Qt::Key_End:
            break;
        default:
            return false;
        }
        event->accept();
        return true;
    }
};

class BoardPanelOutline final : public QListView {
public:
    using Request = std::function<void(QModelIndex const&, QPoint const&)>;

    BoardPanelOutline(QWidget* parent, Request request) : QListView(parent), m_request(std::move(request))
    {
        setFocusPolicy(Qt::TabFocus);
    }

protected:
    bool viewportEvent(QEvent* event) override
    {
        auto const type = event->type();
        if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick || type == QEvent::MouseButtonRelease) {
            auto* const mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::RightButton) {
                // This list shares selection with Thumbnails. Keep Qt's
                // separate context event, not its incidental selection.
                mouse->accept();
                return true;
            }
            if (type == QEvent::MouseButtonPress)
                setFocus(Qt::MouseFocusReason);
        }
        return QListView::viewportEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent* event) override
    {
        if (event->reason() == QContextMenuEvent::Mouse)
            m_request(indexAt(event->pos()), event->globalPos());
        else if (event->reason() == QContextMenuEvent::Keyboard && hasFocus())
            requestCurrent();
        event->accept();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if ((event->key() == Qt::Key_Menu && event->modifiers() == Qt::NoModifier)
            || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
            if (!event->isAutoRepeat())
                requestCurrent();
            event->accept();
            return;
        }
        QListView::keyPressEvent(event);
    }

private:
    void requestCurrent()
    {
        QRect const visible = visualRect(currentIndex()).intersected(viewport()->rect());
        QPoint const anchor = visible.isEmpty() ? viewport()->rect().center() : visible.bottomLeft() + QPoint(0, 1);
        m_request(currentIndex(), viewport()->mapToGlobal(anchor));
    }

    Request m_request;
};
}  // namespace

void BoardWindow::buildWorkspace()
{
    setDockOptions(AnimatedDocks | AllowNestedDocks | AllowTabbedDocks | GroupedDragging);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    // Keep a side group aligned with the standalone panel beside it.
    setTabPosition(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea, QTabWidget::North);
    m_stage = new BoardStage(&m_document, this);
    setCentralWidget(m_stage);
    connect(m_stage, &BoardStage::message, this, [this](QString const& text) {
        statusBar()->showMessage(text, 3000);
    });
    m_thumbnailDock = new QDockWidget(tr("Thumbnails"), this);
    m_thumbnailDock->setObjectName(QStringLiteral("BoardThumbnailDock"));
    m_thumbnailDock->setAllowedAreas(Qt::AllDockWidgetAreas);
    m_thumbnails = new BoardThumbnails(&m_document, m_thumbnailDock);
    m_thumbnails->setAccessibleName(m_thumbnailDock->windowTitle());
    m_thumbnailDock->setWidget(m_thumbnails);
    addDockWidget(Qt::BottomDockWidgetArea, m_thumbnailDock);
    setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
    connect(m_thumbnails, &BoardThumbnails::panelSelected, this, [this](int shot, int panel) {
        if (preparePanelNavigation(shot, panel)) {
            selectPanel(shot, panel);
        } else {
            // Qt has already changed the shared item selection, but the Stage has not moved.
            m_thumbnails->selectPanel(m_selected.first, m_selected.second);
            m_outline->scrollTo(m_thumbnails->currentIndex());
        }
    });
    connect(m_thumbnails, &BoardThumbnails::panelContextRequested, this, &BoardWindow::showPanelContext);
    connect(m_thumbnails, &BoardThumbnails::panelDropped, this, &BoardWindow::dropPanel);
    m_thumbnails->setDropPreviewAllowed([this](int sourceShot, int sourcePanel, int targetShot, int targetPanel,
                                                bool after, bool wholeScene) {
        return panelDropState(sourceShot, sourcePanel, targetShot, targetPanel, after, wholeScene) == PanelDropState::Ready;
    });
    connect(m_thumbnailDock, &QDockWidget::dockLocationChanged, m_thumbnails, [this](Qt::DockWidgetArea area) {
        if (area != Qt::NoDockWidgetArea)
            m_thumbnails->setVertical(area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea);
    });

    m_layerDock = new QDockWidget(tr("Panel Layers"), this);
    m_layerDock->setObjectName(QStringLiteral("BoardLayerDock"));
    m_layers = new BoardLayers(&m_document, m_layerDock);
    m_layerDock->setWidget(m_layers);
    addDockWidget(Qt::RightDockWidgetArea, m_layerDock);

    m_captionDock = new QDockWidget(tr("Inspector"), this);
    m_captionDock->setObjectName(QStringLiteral("BoardCaptionDock"));
    m_inspectorTabs = new BoardInspectorTabs(m_captionDock);
    m_inspectorTabs->setObjectName(QStringLiteral("BoardInspectorTabs"));
    m_captions = new BoardCaptions(&m_document, m_inspectorTabs);
    m_captions->setStandaloneDurationBlock([this] {
        if (!m_stage->canvas()->textEntryActive())
            return false;
        QString const hint = tr("Use Go to Stage to finish or cancel the text, then confirm the duration again.");
        if (statusBar()->currentMessage() != hint)
            statusBar()->showMessage(hint, 4000);
        return true;
    });
    m_inspectorTabs->addTab(m_captions, tr("Panel"));
    m_outline = new BoardPanelOutline(m_inspectorTabs, [this](QModelIndex const& index, QPoint const& anchor) {
        showOutlineContext(index, anchor);
    });
    m_outline->setObjectName(QStringLiteral("BoardPanelOutline"));
    m_outline->setAccessibleName(tr("Storyboard List"));
    m_outline->setModel(m_thumbnails->model());
    m_outline->setSelectionModel(m_thumbnails->selectionModel());
    m_outline->setIconSize(QSize(46, 46));
    m_outline->setUniformItemSizes(true);
    m_inspectorTabs->addTab(m_outline, tr("Storyboard"));
    auto* const listKeys = new BoardPanelListKeys(this);
    m_thumbnails->installEventFilter(listKeys);
    m_outline->installEventFilter(listKeys);
    m_toolProperties = m_stage->createToolProperties(m_inspectorTabs);
    m_toolProperties->setObjectName(QStringLiteral("BoardToolProperties"));
    m_inspectorTabs->addTab(m_toolProperties, tr("Tool Properties"));
    m_library = new BoardLibrary(&m_document, m_inspectorTabs);
    m_inspectorTabs->addTab(m_library, tr("Library"));
    m_captionDock->setWidget(m_inspectorTabs);
    splitDockWidget(m_layerDock, m_captionDock, Qt::Horizontal);
    // Objects: the things of the chosen layer's drawing, one row each; a tab beside Panel Layers.
    m_objectsDock = new QDockWidget(tr("Objects"), this);
    m_objectsDock->setObjectName(QStringLiteral("BoardObjectsDock"));
    // An inactive Objects tab must not force the Stage aside for a long layer name.
    m_objects = new ObjectsPanel(m_objectsDock, ObjectsPanel::HeadingWidth::FitPanel);
    m_objects->setCanvas(m_stage->canvas());
    m_objectsDock->setWidget(m_objects);
    tabifyDockWidget(m_layerDock, m_objectsDock);
    m_layerDock->raise();
    connect(m_objects, &ObjectsPanel::message, this, [this](QString const& text) { statusBar()->showMessage(text, 4000); });
    connect(m_layers, &BoardLayers::layerSelected, this, [this](int layer) {
        int const previous = m_stage->activeLayer();
        auto* const canvas = m_stage->canvas();
        if (layer != previous && canvas->textEntryActive()) {
            // Settle against the old Stage layer before changing the owner used by the artwork callback.
            auto const [shot, panel] = m_selected;
            auto const* target = m_document.panel(shot, panel);
            QPointer<QWidget> const focus = QApplication::focusWidget();
            bool const playing = m_playback->playing();
            bool const composing = canvas->textEntryComposing();
            if (!target || layer < 0 || layer >= target->layers.size() || playing || composing
                || !m_stage->commitTextForPanel(shot, panel)) {
                m_layers->restoreLayerSelection(previous);
                QString const hint = playing ? tr("Stop playback, then use Go to Stage to finish or cancel the text.")
                    : composing ? tr("Use Go to Stage to finish composing the text before changing layers.")
                    : tr("Stage text was kept. Use Go to Stage to copy or cancel it before changing layers.");
                statusBar()->showMessage(hint, 4000);
                return;
            }
            if (focus && m_layers->isAncestorOf(focus) && focus->isVisible() && focus->isEnabled())
                focus->setFocus(Qt::OtherFocusReason);
        }
        m_stage->chooseLayer(layer);
        m_library->setPanel(m_selected.first, m_selected.second, layer);
    });
    connect(m_library, &BoardLibrary::importRequested, this, [this] { importBoardImages(QStringLiteral("library")); });
    buildTimeline();
    auto watchReviewScroll = [this](QListView* list, bool& browsing) {
        auto scrolled = [this, list, &browsing] {
            browsing = m_playback->playing() && reviewingElsewhere(*list);
        };
        for (auto* rail : {list->horizontalScrollBar(), list->verticalScrollBar()}) {
            auto const manual = std::make_shared<bool>(false);
            // A native slider action precedes its value change. Layout and scrollTo
            // change the value directly and must not be mistaken for browsing.
            connect(rail, &QScrollBar::actionTriggered, this, [rail, manual] {
                *manual = rail->sliderPosition() != rail->value();
            });
            connect(rail, &QScrollBar::valueChanged, this, [manual, scrolled] {
                if (std::exchange(*manual, false))
                    scrolled();
            });
        }
        return scrolled;
    };
    auto const thumbScrolled = watchReviewScroll(m_thumbnails, m_browsingThumbnailsDuringReview);
    watchReviewScroll(m_outline, m_browsingOutlineDuringReview);
    connect(m_thumbnails, &BoardThumbnails::precisionWheelScrolled, this, thumbScrolled);
    connect(m_playback, &BoardPlayback::playingChanged, this, [this] {
        m_browsingThumbnailsDuringReview = m_browsingOutlineDuringReview = false;
    });
    connect(m_playback, &BoardPlayback::playingChanged, m_thumbnails, &BoardThumbnails::clearDropPreview);
    connect(m_stage->canvas(), &Canvas::textEntryOpened, m_thumbnails, &BoardThumbnails::clearDropPreview);
    m_layers->setFlagEditBlock([this] {
        // Changing a layer flag refreshes Stage's scratch scene, which still owns this text.
        if (!m_stage->canvas()->textEntryActive())
            return false;
        statusBar()->showMessage(m_playback->playing()
            ? tr("Stop playback, then use Go to Stage to finish or cancel the text.")
            : tr("Use Go to Stage to finish or cancel the text before changing layer visibility or lock."), 4000);
        return true;
    });
}

void BoardWindow::refreshWorkspace()
{
    dismissPanelMenus();
    auto const followedOffset = std::exchange(m_followedPanelOffset, std::nullopt);
    m_playback->stop();
    if (m_captions->writingCaption())
        return;
    if (m_stage->writingArtwork()) {
        m_thumbnails->refreshPanel(m_selected.first, m_selected.second);
        m_layers->refreshLayerPreview(m_stage->activeLayer());
        return;
    }
    int const previousStart = m_timeline->panelStart(m_selected.first, m_selected.second);
    int const offset = followedOffset.value_or(previousStart < 0 ? 0 : m_timeline->frame() - previousStart);
    m_stage->hidePreview();
    m_timeline->setProject(m_document.project());
    m_playback->setLength(m_timeline->length());
    m_thumbnails->rebuild();
    auto const& shots = m_document.project().shots;
    if (shots.isEmpty()) {
        selectPanel(-1, -1);
        return;
    }
    int const shot = std::clamp(m_selected.first, 0, int(shots.size()) - 1);
    int const panel = std::clamp(m_selected.second, 0, int(shots[shot].panels.size()) - 1);
    int const start = m_timeline->panelStart(shot, panel);
    int const within = std::clamp(offset, 0, shots[shot].panels[panel].length - 1);
    m_playback->seek(start + within, false);
    m_timeline->setFrame(start + within, true);
    selectPanel(shot, panel, false, false, followedOffset.has_value());
    if (m_cameraPreview)
        showPlaybackFrame(start + within);
}

bool BoardWindow::preparePanelNavigation(int shot, int panel)
{
    if (m_selected == qMakePair(shot, panel))
        return true;
    bool const draft = m_stage->canvas()->textEntryActive();
    if (!m_document.panel(shot, panel)) {
        if (draft)
            statusBar()->showMessage(tr("This panel is no longer available. Stage text was kept."), 3000);
        return false;
    }
    if (!draft)
        return true;

    QPointer<QWidget> const focus = QApplication::focusWidget();
    if (!m_stage->commitTextForPanel(m_selected.first, m_selected.second)) {
        statusBar()->showMessage(tr("Stage text was kept. Copy or cancel it before changing panels."), 3000);
        return false;
    }
    // An explicit text commit normally focuses the Canvas. Keep the list or
    // Timeline that initiated the move focused instead, when it is still live.
    if (focus && focus->isVisible() && focus->isEnabled() && QApplication::focusWidget() != focus)
        focus->setFocus(Qt::OtherFocusReason);
    return true;
}

void BoardWindow::selectPanel(int shot, int panel, bool fit, bool syncTiming, bool keepLayer)
{
    if (m_selected != qMakePair(shot, panel))
        dismissPanelMenus();
    if (syncTiming) {
        int const frame = std::max(0, m_timeline->panelStart(shot, panel));
        m_playback->seek(frame, false);
        m_timeline->setFrame(frame, true);
        m_stage->hidePreview();
    }
    m_selected = {shot, panel};
    int const layer = m_layers->showPanel(shot, panel, keepLayer);
    m_library->setPanel(shot, panel, layer);
    m_stage->showPanel(shot, panel, layer, fit);
    int const start = m_timeline->panelStart(shot, panel);
    if (start >= 0)
        m_stage->setCameraFrame(std::max(0, m_timeline->frame() - start), m_timeline->frame());
    m_captions->showPanel(shot, panel);
    bool const passiveReview = !syncTiming && m_playback->playing();
    bool const keepCards = passiveReview && m_browsingThumbnailsDuringReview && reviewingElsewhere(*m_thumbnails);
    bool const keepOutline = passiveReview && m_browsingOutlineDuringReview && reviewingElsewhere(*m_outline);
    m_thumbnails->selectPanel(shot, panel, !keepCards);
    if (!keepOutline)
        m_outline->scrollTo(m_thumbnails->currentIndex());
    m_outline->viewport()->update();
    // When playback reaches the page already being browsed, resume normal following.
    m_browsingThumbnailsDuringReview = keepCards && reviewingElsewhere(*m_thumbnails);
    m_browsingOutlineDuringReview = keepOutline && reviewingElsewhere(*m_outline);
    updatePanelActions();
    if (syncTiming && m_cameraPreview)
        showPlaybackFrame(m_timeline->frame());
}

void BoardWindow::updatePanelActions()
{
    auto enabled = [this](char const* id, bool value) {
        if (auto* action = m_actions->action(QLatin1String(id)))
            action->setEnabled(value);
    };
    auto const& shots = m_document.project().shots;
    auto const [shot, panel] = m_selected;
    bool const selected = shot >= 0 && shot < shots.size() && panel >= 0 && panel < shots[shot].panels.size();
    enabled("BoardNewScene", selected);
    enabled("BoardDuplicateScene", selected);
    enabled("BoardRemoveScene", selected && shots.size() > 1);
    enabled("BoardSplitScene", selected && panel > 0);
    enabled("BoardSplitProject", selected && shots.size() > 1);
    enabled("BoardSceneDetails", selected);
    bool const namesLocked = selected && shots[shot].namesLocked;
    enabled("BoardLockSceneNames", selected);
    m_actions->setChecked(QStringLiteral("BoardLockSceneNames"), namesLocked);
    enabled("BoardRenamePanel", selected && m_customPanelNames && !namesLocked);
    enabled("BoardRenameSequence", selected && !shots[shot].sequence.trimmed().isEmpty());
    enabled("BoardRenameAct", selected && !shots[shot].act.trimmed().isEmpty());
    enabled("BoardNewPanel", selected);
    enabled("BoardDuplicatePanel", selected);
    enabled("BoardRemovePanel", selected && shots[shot].panels.size() > 1);
    enabled("BoardSplitPanel", selected && shots[shot].panels[panel].length > 1);
    enabled("BoardCaptionAdd", selected);
    enabled("BoardCaptionRemove", selected);
    enabled("BoardUpdateCaptionCsv", selected);
    enabled("BoardFindCaption", selected);
    enabled("BoardPanelDuration", selected);
    enabled("BoardDissolve", selected && shot > 0);
    for (auto id : {"BoardImportImageLayers", "BoardImportImageScenes", "BoardExportFrame",
                    "BoardExportPdf", "BoardExportCsv", "BoardExportReviewSheet", "BoardExportMovie", "BoardExportImages",
                    "BoardExportAnimation", "BoardExportSelectedAnimationScene", "BoardExportAnimationRange"})
        enabled(id, selected);
    enabled("BoardImportImageLibrary", !m_document.path().isEmpty() && m_document.project().library.size() < BoardProject::maxLibraryItems);
    updatePlaybackActions();
    updateCameraActions();
}

void BoardWindow::chooseStageTool(QString const& tool)
{
    m_playback->stop();
    m_cameraPreview = false;
    m_actions->setChecked(QStringLiteral("BoardCameraPreview"), false);
    m_stage->hidePreview();
    m_stage->chooseTool(tool);
}
void BoardWindow::fitStage() { m_stage->fit(); }
void BoardWindow::zoomStage(QString const& direction) { m_stage->zoom(direction == QLatin1String("in")); }
void BoardWindow::populateLayerMenu(QMenu* menu) { m_layers->populateMenu(menu); }

void BoardWindow::regenerateThumbnails()
{
    m_thumbnails->refreshAll();
    statusBar()->showMessage(tr("Panel thumbnails refreshed."), 2500);
}

void BoardWindow::editCaptionFields(QString const& operation)
{
    m_captions->editFields(operation == QLatin1String("add"));
}
