// Eclipse - the main window: its views put in their panels; the Camera view and the Timeline with their toolbars.
#include "animation/ui/window/MainWindow.h"
#include "animation/ui/window/CameraRenderFooter.h"
#include "actions/widgets/ElidedLabel.h"
#include "animation/ui/window/DrawingInputNotice.h"
#include "colour/spaces/ColourConfig.h"
#include <QMessageBox>
#include <QScrollArea>
#include <QScrollBar>
#include "model/geometry/Deform.h"

#include <QActionGroup>
#include <QApplication>
#include <QSignalBlocker>
#include <QComboBox>
#include <QSettings>
#include <QRegion>
#include <QScreen>
#include <QDockWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QShortcutEvent>
#include <QToolButton>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextLayout>
#include <QMenu>
#include <QPainter>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QStyledItemDelegate>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>

#include "actions/manager/ActionManager.h"
#include "actions/dialogs/ShortcutsDialog.h"
#include "actions/theme/Theme.h"
#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include "canvas/ObjectsPanel.h"
#include "canvas/SnapControls.h"
#include "canvas/Canvas.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/io/MovieExport.h"
#include "animation/ui/views/NodeView.h"
#include "animation/ui/views/NodeLibraryView.h"
#include "animation/ui/panels/PalettePanel.h"
#include "animation/ui/panels/SubstitutionPanel.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "animation/ui/window/WelcomeDialog.h"
#include "animation/ui/panels/LibraryView.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/views/DepthView.h"
#include "animation/ui/views/LipSyncView.h"
#include "animation/ui/views/PerspectiveView.h"

#include "animation/ui/window/MainWindowPrivate.h"
#include "animation/ui/panels/ToolProperties.h"

// ---- views and toolbars -------------------------------------------------------------------
// Each view sits in a panel under the toolbar that belongs to it.

namespace {

class PlaybackRangeSpinBox final : public QSpinBox {
public:
    using QSpinBox::QSpinBox;

protected:
    bool event(QEvent* event) override
    {
        // The range editor's native Enter commit takes priority over Play/Pause.
        if (event->type() == QEvent::ShortcutOverride) {
            auto const* const key = static_cast<QKeyEvent const*>(event);
            if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
                && (key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::KeypadModifier)) {
                event->accept();
                return true;
            }
        }
        return QSpinBox::event(event);
    }
};

class PlaybackFrameFields final : public QWidgetAction {
public:
    PlaybackFrameFields(QToolBar* bar, QWidget* fields, QSpinBox const* start, QSpinBox const* stop, QList<QAction*> commands)
        : QWidgetAction(bar), m_fields(fields)
    {
        QString const title = MainWindow::tr("Frame and Playback Range");
        setObjectName(QStringLiteral("PlaybackFrameFields"));
        setText(title);
        auto* const menu = new QMenu(title, bar);
        setMenu(menu);
        auto const populate = [bar, menu, start, stop, commands] {
            menu->clear();
            // The inline fields are hidden here and either endpoint may be outside the ruler.
            auto* const readout = menu->addAction(MainWindow::tr("Playback range: %1\u2013%2").arg(start->value()).arg(stop->value()));
            readout->setObjectName(QStringLiteral("PlaybackRangeReadout"));
            readout->setEnabled(false);
            for (QAction* command : commands) {
                // A command explicitly placed in this toolbar already has its own entry.
                if (command && !bar->actions().contains(command))
                    menu->addAction(command);
            }
        };
        populate();
        connect(menu, &QMenu::aboutToShow, menu, populate);
    }

protected:
    QWidget* createWidget(QWidget* parent) override
    {
        // The embedded toolbar omits addWidget() default widgets from its popup. An inline
        // representation here lets the same native overflow show the submenu, not hidden fields.
        if (!qobject_cast<QToolBar*>(parent))
            return nullptr;
        m_fields->setParent(parent);
        return m_fields;
    }

private:
    QWidget* const m_fields;
};

} // namespace

// The frame round a view: its outline is lit while the view is the one in use.
namespace {
// Preferences: the view in use has a red border round it (on), or looks as the others do.
bool gViewBorder = true;
QColor gViewBorderColour(0x38, 0xa0, 0xb0);
// While a template is edited: the Camera view's border in its own colour (Preferences > Templates), whether in use or not.
QColor gTemplateEditBorder;

class CameraSoloButton final : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent* event) override
    {
        if (width() >= sizeHint().width() || icon().isNull()) {
            QToolButton::paintEvent(event);
            return;
        }
        // In a narrow title strip keep the same control and show the Solo glyph instead of clipped text.
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.toolButtonStyle = Qt::ToolButtonIconOnly;
        option.iconSize = QSize(14, 14);
        option.text.clear();
        QStylePainter painter(this);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }
};

class CameraPlaybackSoloLabel final : public QLabel {
public:
    CameraPlaybackSoloLabel(QIcon const& icon, QWidget* parent) : QLabel(parent), m_icon(icon) {}

    QSize minimumSizeHint() const override
    {
        return QSize(0, QLabel::minimumSizeHint().height());
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        if (width() >= sizeHint().width() || m_icon.isNull()) {
            QLabel::paintEvent(event);
            return;
        }
        // Keep the existing Solo glyph instead of clipping the status in a tight title strip.
        int const edge = std::min({14, contentsRect().width(), contentsRect().height()});
        if (edge <= 0)
            return;
        QStylePainter painter(this);
        painter.drawItemPixmap(contentsRect(), Qt::AlignCenter, m_icon.pixmap(QSize(edge, edge), devicePixelRatioF()));
    }

private:
    QIcon const m_icon;
};

class ObjectsDeleteShortcut final : public QObject {
public:
    ObjectsDeleteShortcut(QAction* action, ObjectsPanel* objects) : QObject(objects), m_objects(objects)
    {
        action->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Shortcut && QApplication::focusWidget() == m_objects->list()
            && !QApplication::activePopupWidget()) {
            auto const* const shortcut = static_cast<QShortcutEvent const*>(event);
            auto const* const action = qobject_cast<QAction*>(watched);
            if (action && action->isEnabled() && !shortcut->isAmbiguous()) {
                // Even with nothing chosen, Delete here must not fall through to the Camera tool.
                m_objects->deleteChosen();
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    ObjectsPanel* const m_objects;
};

class ObjectNameDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    bool eventFilter(QObject* editor, QEvent* event) override
    {
        // The inline name editor owns its submit key while it has focus, not Animation playback.
        if (event->type() == QEvent::ShortcutOverride && qobject_cast<QLineEdit*>(editor)) {
            auto const* const key = static_cast<QKeyEvent const*>(event);
            if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
                && (key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::KeypadModifier)) {
                event->accept();
                return true;
            }
        }
        return QStyledItemDelegate::eventFilter(editor, event);
    }
};

class ViewFrame : public QFrame {
public:
    using QFrame::QFrame;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        if (gTemplateEditBorder.isValid() && property("cameraFrame").toBool()) {
            painter.setPen(QPen(gTemplateEditBorder, 2));
            painter.drawRect(rect().adjusted(1, 1, -1, -1));
            return;
        }
        painter.setPen(property("active").toBool() && gViewBorder ? gViewBorderColour : palette().color(QPalette::Mid));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }
};
}  // namespace

void MainWindow::setCurrentViewBorder(bool on)
{
    gViewBorder = on;
    for (QFrame* const frame : findChildren<QFrame*>(QStringLiteral("ViewFrame")))
        frame->update();
}

bool MainWindow::currentViewBorder() const
{
    return gViewBorder;
}

void MainWindow::setCurrentViewBorderColour(QColor const& colour)
{
    gViewBorderColour = colour;
    for (QFrame* const frame : findChildren<QFrame*>(QStringLiteral("ViewFrame")))
        frame->update();
}

QColor MainWindow::currentViewBorderColour() const
{
    return gViewBorderColour;
}

void MainWindow::setTemplateEditBorder(QColor const& colour)
{
    gTemplateEditBorder = colour;
    for (QFrame* const frame : findChildren<QFrame*>(QStringLiteral("ViewFrame")))
        frame->update();
}

QColor MainWindow::templateEditBorderShown() const
{
    return gTemplateEditBorder;
}

static QFrame* viewFrame(QWidget* content, QWidget* parent)
{
    QFrame* const frame = new ViewFrame(parent);
    frame->setObjectName(QStringLiteral("ViewFrame"));
    QVBoxLayout* const layout = new QVBoxLayout(frame);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);
    layout->addWidget(content);
    return frame;
}

static QWidget* viewPanel(QToolBar* toolbar, QWidget* view, QWidget* parent)
{
    QWidget* const panel = new QWidget(parent);
    QVBoxLayout* const layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    if (toolbar) {
        toolbar->setIconSize(QSize(24, 24));
        layout->addWidget(toolbar);
    }
    layout->addWidget(view, 1);
    return panel;
}

// A view in a panel of its own, which can be dragged about, tabbed with others, or floated.
QDockWidget* MainWindow::addView(QString const& title, QString const& name, QWidget* content, Qt::DockWidgetArea area)
{
    QDockWidget* const d = new QDockWidget(title, this);
    d->setObjectName(name);
    d->setProperty("defaultPanelTitle", title);
    QScrollArea* const room = new QScrollArea(d);
    room->setObjectName(QStringLiteral("ViewRoom"));
    room->setFrameShape(QFrame::NoFrame);
    room->setWidgetResizable(true);
    room->setMinimumSize(24, 16);     // (a scroll area would ask for room for its scroll bars)
    room->setWidget(viewFrame(content, room));
    d->setWidget(room);
    addDockWidget(area, d);
    m_docks << d;
    // Wherever a view goes, the tabs of the panels follow.
    auto stale = [this] {
        if (m_tabsStale)
            return;
        m_tabsStale = true;
        QTimer::singleShot(0, m_actions, [this] { refreshViewTabs(); });
    };
    connect(d, &QDockWidget::dockLocationChanged, m_actions, stale);
    connect(d, &QDockWidget::topLevelChanged, m_actions, stale);
    connect(d, &QDockWidget::visibilityChanged, m_actions, stale);
    connect(d, &QDockWidget::windowTitleChanged, m_actions, stale);
    // A tab renamed (Rename Tab, in the view's menu) keeps its name.
    if (QString const renamed = settings().value(QStringLiteral("viewNames/") + name).toString(); !renamed.isEmpty())
        d->setWindowTitle(renamed);
    return d;
}

void MainWindow::createViews()
{
    createCameraView();
    createTimelineView();

    ToolProperties* const properties = new ToolProperties(m_document, m_canvas, m_actions, m_envelopePoints, this);
    connect(properties, &ToolProperties::envelopePointsChanged, this, [this](int count) { m_envelopePoints = count; });
    connect(properties, &ToolProperties::envelopeOutlineChanged, this, [this](bool on) { m_envelopeOutline = on; });
    connect(properties, &ToolProperties::clearWeightsRequested, this, [this] {
        if (layer() >= 0 && layer() < m_document->scene().layers.size() && !m_document->scene().layers[layer()].skin.isEmpty())
            m_document->editLayers({layer()}, tr("Clear Painted Weights"), [](Layer& l) { l.skin.clear(); });
    });
    m_refreshToolProperties = [properties] { properties->refresh(); };
    addView(tr("Tool Properties"), QStringLiteral("ToolPropertiesDock"), scrollingView(properties), Qt::RightDockWidgetArea);

    m_layerPanel = new LayerPanel(m_document, this);
    addView(tr("Layer Properties"), QStringLiteral("LayerPropertiesDock"), scrollingView(m_layerPanel), Qt::RightDockWidgetArea);

    m_substitution = createSubstitutionPanel(this);
    addView(tr("Drawing Substitution"), QStringLiteral("DrawingSubstitutionDock"), m_substitution, Qt::RightDockWidgetArea);

    m_palette = new PalettePanel(m_document, this);
    addView(tr("Colour"), QStringLiteral("ColourDock"), m_palette, Qt::RightDockWidgetArea);

    createXsheetView();

    // ---- views that are not in the usual arrangement: opened from the Windows menu ----
    createWindowsMenuViews();
    addView(tr("Onion Skin"), QStringLiteral("OnionSkinDock"), scrollingView(createOnionSkinView()), Qt::RightDockWidgetArea)->hide();

    // Library: templates kept in folders, put into the scene by a double click or by dragging.
    m_library = new LibraryView(this);
    connect(m_library, &LibraryView::insertRequested, this, [this](QString const& path) { dropTemplate(path, frame()); });
    connect(m_library, &LibraryView::reviewTemplateInsertionRequested, this, [this] { m_library->reviewTemplateInsertion(frame()); });
    connect(m_library, &LibraryView::createRequested, this, &MainWindow::onActionCreateTemplate);
    m_library->setDocument(m_document);
    m_library->setActions(m_actions);
    connect(m_library, &LibraryView::editTemplateRequested, this, [this](QString const& path) {
        QString error;
        if (!editTemplate(path, &error) && !error.isEmpty())
            QMessageBox::warning(this, tr("Edit Template"), error);
    });
    connect(m_library, &LibraryView::scaleFactorRequested, this, [this] { onActionTemplateScaleFactor(); });
    connect(m_library, &LibraryView::versionSwapRequested, this, &MainWindow::swapTemplateVersion);
    connect(m_library, &LibraryView::replaceDrawingRequested, this, [this](QString const& path) {
        QString error;
        if (!replaceDrawingFromLibrary(path, -1, &error) && !error.isEmpty())
            QMessageBox::warning(this, tr("Replace Drawing"), error);
    });
    // Node Templates (Preferences > Templates): the Library's templates in the Node Library too.
    if (NodeLibraryView* const nodes = findChild<NodeLibraryView*>(QStringLiteral("NodeLibraryView"))) {
        nodes->setTemplateSource([this] { return nodeLibraryTemplates(); });
        connect(nodes, &NodeLibraryView::templateRequested, this, [this](QString const& path) { dropTemplate(path, frame()); });
    }
    connect(m_library, &LibraryView::insertSymbolRequested, this, &MainWindow::insertLibrarySymbol);
    connect(m_library, &LibraryView::newSymbolRequested, this, &MainWindow::onActionCreateEmptySymbolInLibrary);
    connect(m_library, &LibraryView::copySymbolRequested, this, &MainWindow::copyLibrarySymbol);
    connect(m_library, &LibraryView::deleteSymbolRequested, this, [this](int id) { deleteLibrarySymbol(id, true); });
    connect(m_library, &LibraryView::renameSymbolRequested, this, [this](int id, QString const& name) {
        if (!renameLibrarySymbol(id, name))
            QMessageBox::warning(this, tr("Rename Symbol"), tr("Another symbol already has the name \"%1\".").arg(name));
    });
    connect(m_library, &LibraryView::pasteSpecialRequested, this, &MainWindow::onTemplatePasteSpecial);
    connect(m_library, &LibraryView::insertAsSymbolRequested, this, [this](QString const& path) {
        QString error;
        if (insertTemplateAsSymbol(path, frame(), &error) < 0 && !error.isEmpty())
            statusBar()->showMessage(error, 6000);
    });
    connect(m_timeline, &Timeline::templateDropped, this, &MainWindow::dropTemplate);
    connect(m_canvas, &Canvas::templateDropped, this, [this](QString const& path) { dropTemplate(path, frame()); });
    connect(m_canvas, &Canvas::filesDropped, this, &MainWindow::dropPicturesOnCamera);
    connect(m_canvas, &Canvas::selectionModesChanged, this, [this](bool peg, bool element) {
        m_actions->setChecked(QStringLiteral("PegSelectionMode"), peg);
        m_actions->setChecked(QStringLiteral("ElementMode"), element);
    });
    connect(m_canvas, &Canvas::permanentSelectionChanged, this, [this](bool on) { m_actions->setChecked(QStringLiteral("PermanentSelection"), on); });
    addView(tr("Library"), QStringLiteral("LibraryDock"), m_library, Qt::RightDockWidgetArea)->hide();

    // Reference: pictures to look at while drawing (File > Import > To Reference View).
    addView(tr("Reference"), QStringLiteral("ReferenceDock"), makeReferenceView(), Qt::RightDockWidgetArea)->hide();
    // Desk: drawings kept at hand to trace from (Shift and Trace).
    addView(tr("Desk"), QStringLiteral("DeskDock"), createDeskView(), Qt::RightDockWidgetArea)->hide();

    addView(tr("Message Log"), QStringLiteral("MessageLogDock"), createMessageLogView(), Qt::RightDockWidgetArea)->hide();
    // Objects: the things of the current drawing, one row each, to show, hide, lock, name and stack.
    auto* const objects = new ObjectsPanel(this);
    QTreeWidget* const objectList = objects->list();
    objectList->setItemDelegateForColumn(objectList->treePosition(), new ObjectNameDelegate(objectList));
    if (QAction* const editDelete = m_actions->action(QStringLiteral("EditDelete")))
        new ObjectsDeleteShortcut(editDelete, objects);
    objects->setCanvas(m_canvas);
    objects->setOtherTextView([this] { return drawingWindowView(); });
    connect(objects, &ObjectsPanel::message, this, [this](QString const& text) { statusBar()->showMessage(text, 4000); });
    addView(tr("Objects"), QStringLiteral("ObjectsDock"), objects, Qt::RightDockWidgetArea)->hide();
    addView(tr("Scene Markers"), QStringLiteral("SceneMarkersDock"), createSceneMarkersView(), Qt::RightDockWidgetArea)->hide();
    addView(tr("Breakdown Assistant"), QStringLiteral("BreakdownDock"), createBreakdownView(), Qt::RightDockWidgetArea)->hide();

    m_nodeView = new NodeView(m_document, this);
    // Dragged into the Node View: added as by a double click, and - a layer - its node put where it was dropped, as one step.
    connect(m_nodeView, &NodeView::nodeDropped, this, [this](QString const& what, QPointF graphPos) {
        NodeLibraryView* const view = findChild<NodeLibraryView*>();
        if (!view)
            return;
        if (what.startsWith(QLatin1String("effect:"))) {
            if (m_nodeView->graphMode()) {
                // In a graph wired by hand an effect is a node of its own, where it was let go.
                GraphNode n;
                n.kind = GraphNode::EffectNode;
                n.effect = Effect::made(Effect::Type(std::clamp(what.mid(7).toInt(), 0, int(Effect::TypeCount) - 1)));
                m_nodeView->addGraphNode(n, graphPos);
                return;
            }
            view->add(what);        // an effect has no node of its own: it goes on the current layer
            return;
        }
        int const before = int(m_document->scene().layers.size());
        m_document->beginMacro(tr("Add Node"));
        view->add(what);
        if (m_document->scene().layers.size() == before + 1 && layer() >= 0 && layer() < m_document->scene().layers.size()) {
            m_document->setNodePos(layer(), graphPos);
            // (In a graph wired by hand: its node, where it was let go.)
            NodeGraph g = m_document->scene().graph;
            if (int const k = g.nodeIndex(g.layerNode(m_document->scene().layers[layer()].id)); k >= 0) {
                g.nodes[k].at = graphPos;
                g.nodes[k].group = m_nodeView->graphGroup();
                m_document->setGraph(g, tr("Add Node"));
            }
        }
        m_document->endMacro();
    });
    addView(tr("Node View"), QStringLiteral("NodeViewDock"), viewPanel(m_actions->createToolbar(QStringLiteral("NodeViewToolbar"), this), m_nodeView, this), Qt::RightDockWidgetArea);

    // Views dropped on one another share a frame, with a tab each.
    setDockNestingEnabled(true);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    // The views along the bottom run the whole width of the window.
    setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);

    for (QDockWidget* d : std::as_const(m_docks)) {
        ViewTitleBar* const bar = new ViewTitleBar(this, d, &m_docks);
        d->setTitleBarWidget(bar);
        m_titleBars << bar;
        // The views that have a menu of their own show it from the menu button of their strip.
        QString const id = d->objectName();  // the tab label can be renamed, including to another view's name
        if (id == QLatin1String("TimelineDock")) {
            addStoryboardReferenceUpdate(*bar);
            addRepeatPegCycle(*bar);
            addExposurePatterns(*bar, true);
        }
        if (id == QLatin1String("DrawingSubstitutionDock"))
            addDrawingTakes(*bar);
        QString const own = id == QLatin1String("TimelineDock") ? QStringLiteral("menu.timeline")
                            : id == QLatin1String("XsheetDock") ? QStringLiteral("menu.xsheet")
                            : id == QLatin1String("NodeViewDock") ? QStringLiteral("menu.nodeView")
                            : id == QLatin1String("ColourDock") ? QStringLiteral("menu.colourView")
                            : id == QLatin1String("OnionSkinDock") ? QStringLiteral("menu.onionSkinView")
                            : id == QLatin1String("ReferenceDock") ? QStringLiteral("menu.referenceView")
                            : id == QLatin1String("DeskDock") ? QStringLiteral("menu.deskView")
                            : id == QLatin1String("FunctionDock") ? QStringLiteral("menu.functionView") : QString();
        if (!own.isEmpty())
            bar->setViewMenu([this, d, own, ranges = id == QLatin1String("TimelineDock")
                                           ? createPlaybackRangesMenu(*d) : std::function<void(QMenu&)>()] {
                bool const nodeView = own == QLatin1String("menu.nodeView");
                if (nodeView)
                    syncNodeViewChecks();
                QMenu* const menu = m_actions->createMenu(own, this);
                if (menu && own == QLatin1String("menu.colourView"))
                    m_palette->addUsageMapAction(*menu, [this](int layerId) -> QString {
                        if (layerId) {
                            int const index = m_document->scene().layerIndex(layerId);
                            if (index < 0 || m_canvas->hiddenInView(index)
                                || (drawingWindowView() && drawingWindowView()->hiddenInView(index)))
                                return tr("A checked layer is hidden in Camera or Drawing. Show it before remapping.");
                            return {};
                        }
                        if (m_playTimer.isActive() || m_shuttleTimer.isActive())
                            return tr("Pause playback or stop shuttling before remapping palette uses.");
                        if (m_dbReadOnly || !m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
                            return tr("Use Remap Selected Palette Uses in a standalone editable Animation scene.");
                        if (hasSceneTextEditor())
                            return tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it.");
                        for (Canvas const* view : findChildren<Canvas*>())
                            if (view->document() == m_document && (view->textEntryActive() || view->planeInputActive()))
                                return tr("Finish or cancel the current drawing edit before remapping palette uses.");
                        if ((m_timeline && m_timeline->findChild<QLineEdit*>(QStringLiteral("ParameterEntry")))
                            || (m_xsheet && m_xsheet->findChild<QLineEdit*>(QStringLiteral("XsheetEntry"))))
                            return tr("Finish or cancel the active Timeline or Xsheet entry before remapping palette uses.");
                        if (QApplication::activeModalWidget())
                            return tr("Close the active dialog before remapping palette uses.");
                        return {};
                    });
                bool const timeline = own == QLatin1String("menu.timeline");
                if (menu && timeline) {
                    // Bring the current track back without searching the view modes or clicking a different row.
                    if (QAction* const centre = m_actions->action(QStringLiteral("CentreOnSelection"));
                        centre && !menu->actions().contains(centre))
                        menu->insertAction(menu->actions().value(0), centre);
                    ranges(*menu);
                }
                if (menu && (nodeView || timeline) && d->isFloating()) {
                    QAction* const find = m_actions->action(QStringLiteral("FindToolsAndViews"));
                    if (find && !menu->actions().contains(find)) {
                        if (timeline) {
                            menu->insertAction(menu->actions().value(0), find);
                        } else {
                            menu->addSeparator();
                            menu->addAction(find);
                        }
                    }
                }
                return menu;
            });
    }
    qApp->installEventFilter(this);
    // The keyboard focus going into a view makes it the view in use as well (a click does both).
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        for (QWidget* w = now; w && w != this; w = w->parentWidget()) {
            if (w->objectName() == QLatin1String("ViewFrame") && (w->window() == this || w->window() == m_cameraWindow
                || m_docks.contains(qobject_cast<QDockWidget*>(w->window())))) {
                setActiveView(w);
                break;
            }
        }
    });
}

static void keepExpandedCameraOnScreen(QWidget* window, Canvas* camera, QScreen* owner, QRect const& before)
{
    auto const normalPlacement = [](QWidget const* widget) {
        return widget && widget->isVisible() && !widget->isMaximized() && !widget->isFullScreen() && !widget->isMinimized()
            && !widget->property("cameraRedockPending").toBool();
    };
    if (!normalPlacement(window) || !owner)
        return;
    QRect const work = owner->availableGeometry();
    if (!work.contains(before))
        return;
    // Wait for the mode's existing layout to grow the floating window.
    QTimer::singleShot(0, window, [window, canvas = QPointer<Canvas>(camera), screen = QPointer<QScreen>(owner), before, work, normalPlacement] {
        if (!normalPlacement(window) || !canvas || canvas->window() != window || canvas->viewMode() != Canvas::ViewRender
            || canvas->planeInputActive() || !screen || window->screen() != screen || screen->availableGeometry() != work)
            return;
        QRect const now = window->frameGeometry();
        if (now.topLeft() != before.topLeft() || (now.width() <= before.width() && now.height() <= before.height())
            || work.contains(now) || now.width() > work.width() || now.height() > work.height())
            return;
        QRegion offscreen(now);
        for (QScreen const* display : QGuiApplication::screens())
            offscreen -= QRegion(display->availableGeometry());
        if (offscreen.isEmpty())
            return;
        QPoint const inside(std::clamp(now.x(), work.left(), work.right() - now.width() + 1),
                            std::clamp(now.y(), work.top(), work.bottom() - now.height() + 1));
        window->move(window->pos() + inside - now.topLeft());
    });
}

// Camera: the middle of the window.
void MainWindow::createCameraView()
{
    m_canvas = new Canvas(m_document, this);
    new DrawingInputNotice(*m_canvas);
    // Keep a compact Camera preview usable when the bottom dock is pulled up for more Timeline rows.
    m_canvas->setMinimumHeight(112);
    // The Camera view stays in the middle; it has the same strip of tabs as the rest.
    QWidget* const camera = new QWidget(this);
    QVBoxLayout* const layout = new QVBoxLayout(camera);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    ViewTitleBar* const bar = new ViewTitleBar(tr("Camera"), camera);
    bar->setObjectName(QStringLiteral("CameraTitleBar"));
    bar->setFixedHeight(26);
    auto* const context = new QWidget(bar);
    context->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* const contextRow = new QHBoxLayout(context);
    contextRow->setContentsMargins(0, 0, 0, 0);
    contextRow->setSpacing(0);
    auto* const scope = new ElidedLabel(context);
    scope->setObjectName(QStringLiteral("DrawingViewScope"));
    scope->setTextFormat(Qt::PlainText);
    scope->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    contextRow->addWidget(scope, 1);
    scope->hide();

    auto* const clearSolo = new CameraSoloButton(context);
    clearSolo->setObjectName(QStringLiteral("CameraClearSolo"));
    clearSolo->setText(tr("Clear Solo"));
    QAction const* const solo = m_actions->action(QStringLiteral("ToggleSolo"));
    QIcon const soloIcon = solo ? solo->icon() : QIcon();
    clearSolo->setIcon(soloIcon);
    clearSolo->setToolButtonStyle(Qt::ToolButtonTextOnly);
    clearSolo->setAccessibleName(clearSolo->text());
    QString const soloHelp = tr("Solo is active. Clear the Solo marks without enabling hidden layers.");
    clearSolo->setToolTip(soloHelp);
    clearSolo->setAccessibleDescription(soloHelp);
    clearSolo->setFocusPolicy(Qt::TabFocus);
    clearSolo->setFixedHeight(20);
    clearSolo->setEnabled(false);
    clearSolo->hide();
    contextRow->addWidget(clearSolo, 0, Qt::AlignLeft | Qt::AlignVCenter);

    auto* const playbackSolo = new CameraPlaybackSoloLabel(soloIcon, context);
    playbackSolo->setObjectName(QStringLiteral("CameraPlaybackSolo"));
    playbackSolo->setTextFormat(Qt::PlainText);
    playbackSolo->setText(tr("Timeline Solo"));
    playbackSolo->setAccessibleName(tr("Timeline Solo is on"));
    QString const playbackSoloHelp = tr("Timeline Solo limits the live Camera. Cached previews may show other layers. Pause playback to use Clear Solo.");
    playbackSolo->setToolTip(playbackSoloHelp);
    playbackSolo->setAccessibleDescription(playbackSoloHelp);
    playbackSolo->setFocusPolicy(Qt::NoFocus);
    playbackSolo->hide();
    contextRow->addWidget(playbackSolo, 0, Qt::AlignLeft | Qt::AlignVCenter);
    addCameraContactSheet(*context, *contextRow);
    bar->setContextWidget(context);
    connect(clearSolo, &QToolButton::clicked, m_document, &Document::clearSolo);

    QAction* const play = m_actions->action(QStringLiteral("PlayToggle"));
    auto viewFilterActive = [this, play] {
        if (m_canvas->drawingView() || m_canvas->viewMode() != Canvas::ViewNormal || m_canvas->showsSnapshot()
            || (play ? play->isChecked() : m_playTimer.isActive()))
            return false;
        auto const hidden = m_canvas->viewHidden();
        auto const& layers = m_document->scene().layers;
        return !hidden.isEmpty() && std::any_of(layers.cbegin(), layers.cend(), [&](Layer const& layer) { return hidden.contains(layer.id); });
    };
    bar->setViewMenu([this, viewFilterActive] {
        QMenu* const menu = m_actions->createMenu(QStringLiteral("menu.cameraView"), this);
        if (menu && viewFilterActive()) {
            auto const actions = menu->actions();
            auto const found = std::find_if(actions.cbegin(), actions.cend(), [](QAction const* action) {
                return action->objectName() == QLatin1String("ShowHiddenLayers");
            });
            if (found != actions.cend() && found != actions.cbegin()) {
                menu->removeAction(*found);
                menu->insertAction(actions.first(), *found);
            }
        }
        if (menu && m_cameraWindow && m_canvas->viewMode() == Canvas::ViewRender) {
            auto* const status = m_cameraPanel->findChild<QWidget*>(QStringLiteral("CameraStatusBar"));
            auto* const controls = camera_render_footer::inlineControls(status);
            auto* const resolution = controls && controls->isHidden()
                ? controls->findChild<QComboBox*>(QStringLiteral("PreviewResolution")) : nullptr;
            if (resolution) {
                QPointer<QWidget> const floating = m_cameraWindow;
                auto* const render = new QMenu(tr("Render Controls"), menu);
                render->setObjectName(QStringLiteral("CameraCompactRenderMenu"));
                menu->insertMenu(menu->actions().value(0), render);
                for (char const* id : {"RenderCurrentFrame", "ViewAutoRender"})
                    if (QAction* const action = m_actions->action(QLatin1String(id))) {
                        menu->removeAction(action);
                        render->addAction(action);
                    }
                render->addSeparator();
                auto* const values = render->addMenu(tr("Preview Resolution: %1").arg(resolution->currentText()));
                values->setObjectName(QStringLiteral("CameraCompactPreviewResolution"));
                auto* const choices = new QActionGroup(values);
                for (int i = 0; i < resolution->count(); ++i) {
                    auto* const action = values->addAction(resolution->itemText(i));
                    action->setCheckable(true);
                    action->setChecked(i == resolution->currentIndex());
                    action->setData(resolution->itemData(i));
                    choices->addAction(action);
                    connect(action, &QAction::triggered, resolution, [this, floating, controls, resolution, i] {
                        if (floating && floating == m_cameraWindow && controls->isHidden()
                            && m_canvas->viewMode() == Canvas::ViewRender)
                            resolution->setCurrentIndex(i);
                    });
                }
            }
        }

        if (menu) {
            if (QAction* const compare = m_actions->action(QStringLiteral("CompareCameraFrames")))
                menu->addAction(compare);
            if (!m_canvas->drawingView())
                addCameraRegistrationGuideMenu(*menu);
        }
        return menu;
    });
    auto updateCameraSolo = [this, bar, clearSolo, playbackSolo, play] {
        Scene const& scene = m_document->scene();
        bool const active = !m_canvas->drawingView() && m_canvas->viewMode() == Canvas::ViewNormal && !m_canvas->showsSnapshot()
                            && scene.soloMode && std::any_of(scene.layers.cbegin(), scene.layers.cend(), [](Layer const& layer) { return layer.solo; });
        bool const playing = play ? play->isChecked() : m_playTimer.isActive();
        // Transport keeps local editing unavailable, but the Solo setting itself remains relevant.
        playbackSolo->setVisible(active && playing);
        bool const show = active && !playing;
        if (show == !clearSolo->isHidden())
            return;
        bool const heldFocus = clearSolo->hasFocus();
        clearSolo->setEnabled(show);
        clearSolo->setVisible(show);
        for (QToolButton* const tab : bar->findChildren<QToolButton*>(QStringLiteral("ViewTab"))) {
            if (!tab->isChecked())
                continue;
            if (show) {
                if (auto* const menu = bar->findChild<QToolButton*>(QStringLiteral("ViewMenuButton")))
                    QWidget::setTabOrder(menu, clearSolo);
                QWidget::setTabOrder(clearSolo, tab);
            } else if (heldFocus) {
                tab->setFocus(Qt::TabFocusReason);
            }
            break;
        }
    };
    connect(m_document, &Document::changed, clearSolo, updateCameraSolo);
    connect(m_canvas, &Canvas::snapshotChanged, clearSolo, updateCameraSolo);
    connect(m_canvas, &Canvas::zoomChanged, clearSolo, updateCameraSolo);
    if (play)
        connect(play, &QAction::toggled, clearSolo, updateCameraSolo);

    QAction* const lightTable = m_actions->action(QStringLiteral("LightTable"));
    auto updateDrawingScope = [scope, lightTable](bool drawing) {
        if (!drawing) {
            scope->hide();
            return;
        }
        bool const lit = lightTable && lightTable->isChecked();
        QString const message = lit ? tr("Light Table on. Choose Camera for the scene.")
                                    : tr("Current layer only. Choose Camera for the scene.");
        QString const help = lit ? tr("Light Table shows other visible drawing layers as reference. Choose Camera for the scene.")
                                 : tr("Drawing shows the current layer only. Turn on Light Table to see other visible drawings as reference, or choose Camera for the scene.");
        scope->setFullText(message, help);
        scope->setAccessibleName(message);
        scope->setAccessibleDescription(help);
        scope->show();
    };
    if (lightTable)
        connect(lightTable, &QAction::toggled, scope, [canvas = m_canvas, updateDrawingScope] { updateDrawingScope(canvas->drawingView()); });
    // The view is the Camera view or the Drawing view: a tab for each.
    bar->setTitles({tr("Camera"), tr("Drawing")}, 0);
    auto* const options = bar->findChild<QToolButton*>(QStringLiteral("ViewMenuButton"));
    auto* const hiddenBadge = new QLabel(options);
    hiddenBadge->setObjectName(QStringLiteral("CameraHiddenLayersBadge"));
    hiddenBadge->setAttribute(Qt::WA_TransparentForMouseEvents);
    hiddenBadge->setFocusPolicy(Qt::NoFocus);
    hiddenBadge->hide();
    QString const cameraOptionsTip = options->toolTip();
    if (QAction* const eye = m_actions->action(QStringLiteral("DisableAllOthers"))) {
        // Keep the native Options ellipsis in this unchanged 20-pixel control.
        hiddenBadge->setGeometry(options->width() - 12, 0, 12, 10);
        hiddenBadge->setPixmap(eye->icon().pixmap(QSize(12, 10), options->devicePixelRatioF()));
    }
    QString const filterHelp = tr("Layers hidden in this Camera view. Choose Show Hidden to remove this view filter without changing Timeline Enable switches or Solo marks.");
    auto updateViewFilter = [this, options, hiddenBadge, cameraOptionsTip, filterHelp, viewFilterActive] {
        bool const filtered = viewFilterActive();
        hiddenBadge->setVisible(filtered);
        QString const detail = filtered ? filterHelp : QString();
        if (options->accessibleDescription() != detail)
            options->setAccessibleDescription(detail);
        if (!m_canvas->drawingView()) {
            QString const tip = filtered ? cameraOptionsTip + QLatin1Char('\n') + filterHelp : cameraOptionsTip;
            if (options->toolTip() != tip)
                options->setToolTip(tip);
        }
    };
    connect(m_canvas, &Canvas::viewHiddenChanged, hiddenBadge, updateViewFilter);
    connect(m_document, &Document::changed, hiddenBadge, updateViewFilter);
    connect(m_canvas, &Canvas::snapshotChanged, hiddenBadge, updateViewFilter);
    connect(m_canvas, &Canvas::zoomChanged, hiddenBadge, updateViewFilter);
    if (play)
        connect(play, &QAction::toggled, hiddenBadge, updateViewFilter);
    connect(bar, &ViewTitleBar::titleChosen, m_canvas, [this](int which) { m_canvas->setDrawingView(which == 1); });
    connect(m_canvas, &Canvas::drawingViewChanged, bar, [this, bar, updateDrawingScope, updateCameraSolo, updateViewFilter](bool on) {
        bar->setTitles({tr("Camera"), tr("Drawing")}, on ? 1 : 0);
        updateDrawingScope(on);
        updateCameraSolo();
        updateViewFilter();
        statusBar()->showMessage(on ? tr("Drawing view") : tr("Camera view"), 4000);
    });
    updateCameraSolo();
    updateViewFilter();
    layout->addWidget(bar);
    QWidget* const viewAndStrip = new QWidget(this);
    {
        // Keep all the art buttons reachable without making their height a limit on the dock splitter.
        constexpr int artWidth = 30;
        QScrollArea* const room = new QScrollArea(viewAndStrip);
        room->setObjectName(QStringLiteral("CameraArtScroll"));
        // Keep the scroll track on the inside edge, away from the panel collapse arrows.
        Qt::LayoutDirection const stripDirection = viewAndStrip->layoutDirection();
        room->setLayoutDirection(stripDirection == Qt::LeftToRight ? Qt::RightToLeft : Qt::LeftToRight);
        room->setFrameShape(QFrame::NoFrame);
        room->setWidgetResizable(true);
        room->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        room->setFocusPolicy(Qt::NoFocus);
        room->setFixedWidth(artWidth);
        QScrollBar* const scroll = room->verticalScrollBar();
        connect(scroll, &QScrollBar::rangeChanged, room, [room, scroll](int minimum, int maximum) {
            room->setFixedWidth(artWidth + (maximum > minimum ? scroll->sizeHint().width() : 0));
        });
        QWidget* const strip = new QWidget(room);
        strip->setLayoutDirection(stripDirection);
        strip->setObjectName(QStringLiteral("ArtStrip"));
        strip->setAttribute(Qt::WA_StyledBackground, true);
        strip->setFixedWidth(artWidth);
        QVBoxLayout* const column = new QVBoxLayout(strip);
        column->setContentsMargins(2, 4, 2, 4);
        column->setSpacing(2);
        for (char const* id : {"PreviewAllArt", "SetOverlayArt", "SetLineArt", "SetColourArt", "SetUnderlayArt"}) {
            if (QAction* const a = m_actions->action(QLatin1String(id))) {
                QToolButton* const b = new QToolButton(strip);
                b->setObjectName(QStringLiteral("Art") + QLatin1String(id));
                b->setDefaultAction(a);
                b->setAutoRaise(true);
                b->setIconSize(QSize(20, 20));
                column->addWidget(b);
            }
        }
        column->addStretch(1);
        QHBoxLayout* const across = new QHBoxLayout(viewAndStrip);
        across->setContentsMargins(0, 0, 0, 0);
        across->setSpacing(0);
        across->addWidget(m_canvas, 1);
        room->setWidget(strip);
        across->addWidget(room);
    }
    connect(m_canvas, &Canvas::showGuidesChanged, this, [this](bool on) { m_actions->setChecked(QStringLiteral("ShowGuides"), on); });
    connect(m_canvas, &Canvas::artChanged, this, [this](int art) {
        m_actions->setChecked(art == Canvas::ColourArt ? QStringLiteral("SetColourArt") : art == Canvas::OverlayArt ? QStringLiteral("SetOverlayArt")
                              : art == Canvas::UnderlayArt ? QStringLiteral("SetUnderlayArt") : QStringLiteral("SetLineArt"), true);
        if (QAction* const a = m_actions->action(QStringLiteral("SwitchArt")))
            a->setText(art == Canvas::ColourArt ? tr("Switch To Line Art") : tr("Switch To Colour Art"));
        updateStatus();
    });
    QToolBar* const cameraBar = m_actions->createToolbar(QStringLiteral("CameraViewToolbar"), this);
    QWidget* const panel = viewPanel(cameraBar, viewAndStrip, this);
    // Snapping at the right of the view's toolbar.
    auto addSnapping = [this](QToolBar* bar) {
        QWidget* const space = new QWidget(bar);
        space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        bar->addWidget(space);
        bar->addWidget(new SnapControls(m_canvas, bar));
    };
    if (cameraBar)
        addSnapping(cameraBar);
    // The Drawing view has a toolbar of its own, shown in place of the Camera view's while the view is the Drawing view.
    if (QToolBar* const drawingBar = m_actions->createToolbar(QStringLiteral("DrawingViewToolbar"), this)) {
        drawingBar->setIconSize(QSize(24, 24));
        addSnapping(drawingBar);
        static_cast<QVBoxLayout*>(panel->layout())->insertWidget(1, drawingBar);
        drawingBar->hide();
        connect(m_canvas, &Canvas::drawingViewChanged, this, [cameraBar, drawingBar](bool on) {
            cameraBar->setVisible(!on);
            drawingBar->setVisible(on);
        });
    }
    connect(m_canvas, &Canvas::selectBothArtsChanged, this, [this](bool on) { m_actions->setChecked(QStringLiteral("ApplyToLineAndColourArt"), on); });
    QWidget* const status = new QWidget(panel);
    status->setObjectName(QStringLiteral("CameraStatusBar"));
    status->setAttribute(Qt::WA_StyledBackground, true);
    status->setFixedHeight(28);
    m_zoomLabel = new QToolButton(status);
    m_zoomLabel->setObjectName(QStringLiteral("ZoomLabel"));
    m_zoomLabel->setMinimumWidth(64);
    m_zoomLabel->setAutoRaise(true);
    m_zoomLabel->setPopupMode(QToolButton::InstantPopup);
    m_zoomLabel->setToolTip(tr("Zoom"));
    {
        QMenu* const zoomMenu = new QMenu(m_zoomLabel);
        connect(zoomMenu->addAction(tr("Fit to View")), &QAction::triggered, this, [this] { m_canvas->fitToWindow(); });
        zoomMenu->addSeparator();
        for (int percent : {25, 50, 75, 100, 150, 200, 400, 800})
            connect(zoomMenu->addAction(QStringLiteral("%1%").arg(percent)), &QAction::triggered, this,
                    [this, percent] { m_canvas->setZoomPercent(percent); });
        m_zoomLabel->setMenu(zoomMenu);
    }
    m_messageLabel = new ElidedLabel(status);
    m_messageLabel->setObjectName(QStringLiteral("MessageLabel"));
    m_messageLabel->setAlignment(Qt::AlignCenter);
    // Keep the resting tool width when temporary messages change, so they cannot resize the workspace.
    m_messageLabel->setWidthMode(ElidedLabel::WidthMode::CompactMessage, tr("Brush"));
    auto readout = [status](char const* name) {
        auto* const label = new ElidedLabel(status);
        label->setObjectName(QLatin1String(name));
        label->setTextFormat(Qt::PlainText);
        label->setWidthMode(ElidedLabel::WidthMode::Readout);
        return label;
    };
    m_statusLabel = readout("StatusLabel");
    m_statusLabel->setWidthMode(ElidedLabel::WidthMode::FrameReadout, tr("Fr %1").arg(1));
    m_drawingLabel = readout("DrawingLabel");
    m_colourLabel = readout("ColourLabel");
    m_colourPatch = new QLabel(status);
    m_colourPatch->setObjectName(QStringLiteral("ColourPatch"));
    m_colourPatch->setFixedSize(12, 12);
    QHBoxLayout* const row = new QHBoxLayout(status);
    row->setContentsMargins(4, 0, 4, 0);
    row->setSpacing(1);
    for (char const* id : {"LightTable", "CurrentDrawingOnTop", "CameraMask", "ShowSafeArea"}) {
        if (QAction* const a = m_actions->action(QLatin1String(id))) {
            QToolButton* const b = new QToolButton(status);
            b->setObjectName(QStringLiteral("Status") + QLatin1String(id));
            b->setDefaultAction(a);
            b->setAutoRaise(true);
            b->setIconSize(QSize(18, 18));
            row->addWidget(b);
        }
    }
    {
        // How the view shows the frame (the view modes at the foot of the Camera view).
        QComboBox* const mode = new QComboBox(status);
        mode->setObjectName(QStringLiteral("ViewMode"));
        mode->setAccessibleName(tr("Camera display mode"));
        mode->addItems({tr("Normal View"), tr("Render View"), tr("Matte View"), tr("Depth View")});
        mode->setToolTip(tr("Normal: the frame as you work on it.  Render: as it will be rendered.\n"
                            "Matte: white where the frame is painted, black where it is clear.  Depth: each layer as light as it is near the camera."));
        mode->setFocusPolicy(Qt::TabFocus);
        mode->setProperty("displayModeHelp", mode->toolTip());
        // The Render View's own controls: render the frame again, Auto Render, and the preview resolution.
        QWidget* const renderControls = new QWidget(status);
        renderControls->setObjectName(QStringLiteral("RenderViewControls"));
        QHBoxLayout* const renderRow = new QHBoxLayout(renderControls);
        renderRow->setContentsMargins(0, 0, 0, 0);
        renderRow->setSpacing(1);
        for (char const* id : {"RenderCurrentFrame", "ViewAutoRender"})
            if (QAction* const a = m_actions->action(QLatin1String(id))) {
                QToolButton* const b = new QToolButton(renderControls);
                b->setObjectName(QStringLiteral("Status") + QLatin1String(id));
                b->setDefaultAction(a);
                b->setAutoRaise(true);
                b->setIconSize(QSize(18, 18));
                renderRow->addWidget(b);
            }
        QComboBox* const resolution = new QComboBox(renderControls);
        resolution->setObjectName(QStringLiteral("PreviewResolution"));
        resolution->addItem(tr("Full"), 1);
        resolution->addItem(tr("1/2"), 2);
        resolution->addItem(tr("1/4"), 4);
        resolution->addItem(tr("1/8"), 8);
        resolution->setFocusPolicy(Qt::NoFocus);
        resolution->setToolTip(tr("Preview Resolution\nFactor by which the render resolution is scaled\ndown when the camera view is in render mode."));
        connect(resolution, &QComboBox::currentIndexChanged, m_canvas, [this, resolution](int) { m_canvas->setPreviewReduction(resolution->currentData().toInt()); });
        renderRow->addWidget(resolution);
        renderControls->setVisible(false);
        connect(mode, &QComboBox::currentIndexChanged, m_canvas, [this, renderControls, updateCameraSolo, updateViewFilter](int index) {
            QPointer<QWidget> const floating = index == int(Canvas::ViewRender) && renderControls->isHidden() ? m_cameraWindow : nullptr;
            QRect const before = floating ? floating->frameGeometry() : QRect();
            QPointer<QScreen> const owner = floating ? floating->screen() : nullptr;
            m_canvas->setViewMode(Canvas::ViewMode(index));
            m_actions->setChecked(QStringLiteral("MatteView"), index == int(Canvas::ViewMatte));
            m_actions->setChecked(QStringLiteral("ViewNormalMode"), index == int(Canvas::ViewNormal));
            m_actions->setChecked(QStringLiteral("ViewRenderMode"), index == int(Canvas::ViewRender));
            camera_render_footer::update(m_cameraPanel, m_cameraWindow, index == int(Canvas::ViewRender));
            if (floating)
                keepExpandedCameraOnScreen(floating, m_canvas, owner, before);
            updateCameraSolo();
            updateViewFilter();
        });
        connect(m_canvas, &Canvas::frameRendered, this, &MainWindow::writeRenderedFrame);
        row->addSpacing(6);
        row->addWidget(mode);
        row->addWidget(renderControls);
        // Colour Space View: the display and view the Camera view shows the working space through.
        QComboBox* const viewSpace = new QComboBox(status);
        viewSpace->setObjectName(QStringLiteral("ViewColourSpace"));
        viewSpace->setFocusPolicy(Qt::NoFocus);
        viewSpace->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        viewSpace->setMinimumContentsLength(9);
        viewSpace->setToolTip(tr("Colour Space View\nColour Space used in the camera view."));
        {
            QSettings const s(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
            m_canvas->setViewColourSpace(s.value(QStringLiteral("view/colourDisplay")).toString(), s.value(QStringLiteral("view/colourView")).toString());
        }
        auto fillViewSpace = [this, viewSpace] {
            QSignalBlocker const quiet(viewSpace);
            viewSpace->clear();
            if (!m_document->scene().colourManaged) {
                viewSpace->addItem(tr("No Colour Space Management"));
                viewSpace->setEnabled(false);
                viewSpace->setVisible(false);
                return;
            }
            viewSpace->setEnabled(true);
            viewSpace->setVisible(true);
            std::shared_ptr<Cms::Config const> const c = Cms::config();
            for (QString const& display : c->displayNames()) {
                QStringList const views = c->viewNames(display);
                for (QString const& view : views)
                    viewSpace->addItem(views.size() == 1 || view == display ? display : tr("%1 / %2").arg(display, view), QStringList{display, view});
            }
            int at = viewSpace->findData(QStringList{m_canvas->viewDisplay(), m_canvas->viewView()});
            viewSpace->setCurrentIndex(std::max(at, 0));
            QString why;
            m_canvas->viewColourTransform(&why);
            viewSpace->setToolTip(why.isEmpty() ? tr("Colour Space View\nColour Space used in the camera view.") : tr("Colour Space Unavailable: %1").arg(why));
        };
        connect(viewSpace, &QComboBox::activated, m_canvas, [this, viewSpace] {
            QStringList const chosen = viewSpace->currentData().toStringList();
            if (chosen.size() != 2)
                return;
            m_canvas->setViewColourSpace(chosen[0], chosen[1]);
            QSettings s(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
            s.setValue(QStringLiteral("view/colourDisplay"), chosen[0]);
            s.setValue(QStringLiteral("view/colourView"), chosen[1]);
        });
        connect(m_document, &Document::changed, viewSpace, fillViewSpace);
        connect(this, &MainWindow::colourConfigChanged, viewSpace, fillViewSpace);
        fillViewSpace();
        row->addWidget(viewSpace);
        // Snapshots: the frame as rendered, kept; shown in place of the frame while the button is down, to compare.
        QToolButton* const take = new QToolButton(status);
        take->setObjectName(QStringLiteral("TakeSnapshot"));
        take->setText(tr("Snapshot"));
        take->setAutoRaise(true);
        take->setToolTip(tr("Take Snapshot: keep the current frame as it is rendered, to compare later work with."));
        QToolButton* const show = new QToolButton(status);
        show->setObjectName(QStringLiteral("ShowSnapshot"));
        show->setText(tr("Show Snapshot"));
        show->setAutoRaise(true);
        show->setCheckable(true);
        show->setEnabled(false);
        show->hide();
        show->setToolTip(tr("Show Snapshot: the snapshot in place of the frame (again to hide it)."));
        connect(take, &QToolButton::clicked, m_canvas, [this, show] {
            m_canvas->takeSnapshot();
            show->setEnabled(true);
            show->show();
            statusBar()->showMessage(tr("Snapshot taken of frame %1. Show it to compare.").arg(frame() + 1), 5000);
        });
        connect(show, &QToolButton::toggled, m_canvas, [this](bool on) { m_canvas->setShowSnapshot(on); });
        connect(m_canvas, &Canvas::snapshotChanged, show, [this, show] {
            QSignalBlocker const block(show);
            show->setEnabled(m_canvas->hasSnapshot());
            show->setVisible(m_canvas->hasSnapshot());
            show->setChecked(m_canvas->showsSnapshot());
        });
        row->addWidget(take);
        row->addWidget(show);
    }
    row->addSpacing(8);
    row->addWidget(m_zoomLabel);
    row->addSpacing(8);
    row->addWidget(m_drawingLabel);
    row->addWidget(m_messageLabel, 1);
    row->addWidget(m_statusLabel);
    row->addSpacing(14);
    row->addWidget(m_colourLabel);
    row->addSpacing(4);
    row->addWidget(m_colourPatch);
    connect(m_canvas, &Canvas::pointerMoved, this, [this](QPointF scenePos) {
        Scene const& scene = m_document->scene();
        double const field = scene.height / 24.0;
        if (field <= 0.0)
            return;
        m_pointer = QPointF((scenePos.x() - scene.width / 2.0) / (field * 4.0 / 3.0), -(scenePos.y() - scene.height / 2.0) / field);
        m_pointerKnown = true;
        updateStatus();
    });
    panel->layout()->addWidget(status);
    // The symbol editing stack, over the Camera view while inside a symbol.
    m_symbolTrail = new QWidget(panel);
    m_symbolTrail->setObjectName(QStringLiteral("SymbolTrail"));
    m_symbolTrail->setToolTip(tr("Click on any symbol to go back in the editing stack."));
    QHBoxLayout* const trailRow = new QHBoxLayout(m_symbolTrail);
    trailRow->setContentsMargins(6, 1, 6, 1);
    trailRow->setSpacing(2);
    m_symbolTrail->hide();
    if (QBoxLayout* const column = qobject_cast<QBoxLayout*>(panel->layout()))
        column->insertWidget(0, m_symbolTrail);
    connect(m_document, &Document::changed, this, &MainWindow::updateSymbolTrail);
    connect(m_canvas, &Canvas::viewHiddenChanged, this, &MainWindow::refreshViewHidden);
    connect(m_canvas, &Canvas::zoomChanged, this, [this] { m_zoomLabel->setText(QStringLiteral("%1%").arg(qRound(m_canvas->zoomPercent()))); });
    QFrame* const cameraFrame = viewFrame(panel, camera);
    cameraFrame->setProperty("cameraFrame", true);
    layout->addWidget(cameraFrame, 1);
    // The middle of the window holds it; it can be taken out into a window of its own, or closed.
    QWidget* const holder = new QWidget(this);
    holder->setObjectName(QStringLiteral("MiddleHolder"));
    QVBoxLayout* const held = new QVBoxLayout(holder);
    held->setContentsMargins(0, 0, 0, 0);
    held->addWidget(camera);
    m_cameraPanel = camera;
    connect(bar, &ViewTitleBar::floatRequested, this, &MainWindow::setCameraFloating);
    connect(bar, &ViewTitleBar::closeRequested, this, [this] { setCameraShown(false); });
    connect(bar, &ViewTitleBar::dockRequested, this, [this](int area, bool tabbed) { setCameraDocked(Qt::DockWidgetArea(area), tabbed); });
    setCentralWidget(holder);
}

void MainWindow::createTimelineView()
{
    m_timeline = new Timeline(m_document, this);
    m_timeline->setLayerLockGuard([this](std::optional<int> layer, QWidget* dialogParent) {
        auto const editingUnlockedLayer = [this, layer](Canvas const* view) {
            if (!view || view->document() != m_document || !view->textEntryActive())
                return false;
            auto const& layers = m_document->scene().layers;
            int const edited = view->currentLayer();
            return edited >= 0 && edited < layers.size() && (!layer || *layer == edited) && !layers[edited].locked;
        };
        if (!editingUnlockedLayer(m_canvas) && !editingUnlockedLayer(drawingWindowView()))
            return true;
        QMessageBox::information(dialogParent, tr("Unfinished Text"),
                                 layer ? tr("The layer was not locked. Finish or cancel the active text in Camera or Drawing, "
                                            "then lock the layer again. Return finishes editing; Escape cancels it.")
                                       : tr("No layer locks were changed. Finish or cancel the active text in Camera or Drawing, "
                                            "then lock the layers again. Return finishes editing; Escape cancels it."));
        return false;
    });
    m_timeline->setExplicitCellNavigationGuard([this](int layer, int frame, QWidget* dialogParent) {
        if (m_playTimer.isActive())
            return true;
        auto const leavingComposition = [this, layer, frame](Canvas const* view) {
            if (!view || view->document() != m_document || (view->currentLayer() == layer && view->currentFrame() == frame))
                return false;
            auto const* editor = view->textEntryEditor();
            auto const* layout = editor ? editor->textCursor().block().layout() : nullptr;
            return layout && !layout->preeditAreaText().isEmpty();
        };
        if (!leavingComposition(m_canvas) && !leavingComposition(drawingWindowView()))
            return true;
        QMessageBox::information(dialogParent, tr("Unfinished Text"),
                                 tr("The current cell was not changed. Finish or cancel the text you are composing in Camera or Drawing, then try again."));
        return false;
    });
    // The symbol frame shown over the Camera view follows the current frame.  (Guarded: the Timeline can still say so while
    // the window is being taken apart.)
    connect(m_timeline, &Timeline::currentCellChanged, m_symbolTrail, [this, trail = QPointer<QWidget>(m_symbolTrail), doc = QPointer<Document>(m_document)] {
        if (trail && doc)
            updateSymbolFrameLabel();
    });
    QToolBar* const playback = m_actions->createToolbar(QStringLiteral("PlaybackToolbar"), this);
    // The shared Play action also names the Pause command in menus and overflow.
    if (QAction* const toggle = m_actions->action(QStringLiteral("PlayToggle"))) {
        QString const playLabel = toggle->text();
        QIcon const playIcon = toggle->icon();
        QIcon const pauseIcon = Theme::icon(ActionManager::defaultDirectory(), QStringLiteral("play/pause"));
        connect(toggle, &QAction::toggled, toggle, [toggle, playLabel, playIcon, pauseIcon](bool playing) {
            QString const label = playing ? tr("&Pause") : playLabel;
            toggle->setText(label);
            toggle->setIcon(playing && !pauseIcon.isNull() ? pauseIcon : playIcon);
            QString const tip = QString(label).remove(QLatin1Char('&'));
            QString const key = toggle->shortcut().toString(QKeySequence::NativeText);
            toggle->setToolTip(key.isEmpty() ? tip : QStringLiteral("%1  (%2)").arg(tip, key));
        });
    }
    if (auto* const sound = m_actions->action(QStringLiteral("PlaySound"))) {
        QIcon const enabledIcon = sound->icon();
        QIcon const mutedIcon = Theme::icon(ActionManager::defaultDirectory(), QStringLiteral("play/sound-off"));
        QPointer<QAction> const playing = m_actions->action(QStringLiteral("PlayToggle"));
        auto const describeSound = [sound, enabledIcon, mutedIcon, playing] {
            bool const enabled = sound->isChecked();
            sound->setIcon(enabled || mutedIcon.isNull() ? enabledIcon : mutedIcon);
            QString tip = enabled ? tr("Playback sound setting: On") : tr("Playback sound setting: Off");
            if (playing && playing->isChecked())
                tip += QLatin1Char('\n') + tr("Restart playback to apply sound changes.");
            sound->setToolTip(tip);
        };
        connect(sound, &QAction::toggled, sound, describeSound);
        if (playing)
            connect(playing.data(), &QAction::toggled, sound, describeSound);
        describeSound();
    }
    m_jog = new QSlider(Qt::Horizontal, this);
    m_jog->setObjectName(QStringLiteral("Jog"));
    m_jog->setFixedWidth(70);
    m_jog->setToolTip(tr("Drag to move through the frames"));
    connect(m_jog, &QSlider::valueChanged, this, [this](int v) { m_timeline->setCurrentFrame(v); });
    m_shuttle = new QSlider(Qt::Horizontal, this);
    m_shuttle->setObjectName(QStringLiteral("Shuttle"));
    m_shuttle->setRange(-100, 100);
    m_shuttle->setFixedWidth(60);
    m_shuttle->setToolTip(tr("Shuttle: hold it to the right to run forwards through the frames, to the left to run backwards - the further, the faster. Let go and it springs back."));
    m_shuttleTimer.setInterval(40);
    connect(m_shuttle, &QSlider::sliderPressed, this, [this] {
        if(m_playTimer.isActive()) stop();
        m_shuttleAt = frame();
        m_shuttleClock.start();
        m_shuttleTimer.start();
    });
    connect(m_shuttle, &QSlider::sliderReleased, this, [this] {
        m_shuttleTimer.stop();
        m_shuttle->setValue(0);
    });
    connect(&m_shuttleTimer, &QTimer::timeout, this, &MainWindow::shuttleStep);
    auto box = [](QSpinBox* b, char const* name) {
        b->setObjectName(QLatin1String(name));
        b->setRange(1, 24);
        b->setKeyboardTracking(false);
        return b;
    };
    m_frameBox = box(new QSpinBox(this), "Frame");
    m_frameBox->setKeyboardTracking(true);
    m_startBox = box(new PlaybackRangeSpinBox(this), "Start");
    m_stopBox = box(new PlaybackRangeSpinBox(this), "Stop");
    connect(m_frameBox, &QSpinBox::valueChanged, this, [this](int v) { m_timeline->setCurrentFrame(v - 1); });
    connect(m_startBox, &QSpinBox::valueChanged, this, [this](int v) { setPlayRange(v - 1, std::max(v - 1, playStop())); });
    connect(m_stopBox, &QSpinBox::valueChanged, this, [this](int v) { setPlayRange(std::min(m_playStart, v - 1), v - 1); });
    m_fpsBox = new QComboBox(this);
    m_fpsBox->setObjectName(QStringLiteral("FPS"));
    m_fpsBox->setEditable(true);
    QString const fpsName = tr("Scene frame rate (FPS)");
    m_fpsBox->setAccessibleName(fpsName);
    m_fpsBox->lineEdit()->setAccessibleName(fpsName);
    m_fpsBox->setInsertPolicy(QComboBox::NoInsert);
    for (char const* rate : {"12", "15", "23.976", "24", "25", "29.97", "30", "48", "50", "60"})
        m_fpsBox->addItem(QLatin1String(rate));
    m_fpsBox->setFixedWidth(72);
    auto applyFps = [this] {
        Scene const& scene = m_document->scene();
        bool ok = false;
        double const fps = m_fpsBox->currentText().toDouble(&ok);
        if (ok && fps >= 1.0 && fps <= 240.0 && fps != scene.fps)
            m_document->setSceneSettings(scene.width, scene.height, fps);
        else
            m_fpsBox->setEditText(QString::number(scene.fps, 'g', 6));
    };
    connect(m_fpsBox, &QComboBox::activated, this, applyFps);
    connect(m_fpsBox->lineEdit(), &QLineEdit::editingFinished, this, applyFps);
    if (playback) {
        playback->setIconSize(QSize(22, 22));
        auto named = [playback](QString const& text, QSlider* slider) {
            auto* const label = new QLabel(text, playback);
            label->setBuddy(slider);
            label->setContentsMargins(6, 0, 3, 0);
            label->setToolTip(slider->toolTip());
            slider->setAccessibleName(text);
            playback->addWidget(label);
            playback->addWidget(slider);
        };
        named(tr("Jog"), m_jog);
        named(tr("Shuttle"), m_shuttle);
        auto* const fields = new QWidget(playback);
        auto* const row = new QHBoxLayout(fields);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(playback->style()->pixelMetric(QStyle::PM_ToolBarItemSpacing, nullptr, playback));
        auto field = [row, fields](QString const& name, QSpinBox* editor) {
            auto* const label = new QLabel(name, fields);
            label->setBuddy(editor);
            row->addWidget(label);
            row->addWidget(editor);
        };
        field(tr("  Frame "), m_frameBox);
        field(tr("  Start "), m_startBox);
        field(tr("  Stop "), m_stopBox);
        playback->addAction(new PlaybackFrameFields(playback, fields, m_startBox, m_stopBox, {
            m_actions->action(QStringLiteral("PlayGotoFrame")),
            m_actions->action(QStringLiteral("PlaybackStartFrame")),
            m_actions->action(QStringLiteral("PlaybackStopFrame"))
        }));
        playback->addWidget(new QLabel(tr("  FPS "), this));
        playback->addWidget(m_fpsBox);
    }
    QToolBar* const own = m_actions->createToolbar(QStringLiteral("TimelineViewToolbar"), this);
    QWidget* const panel = new QWidget(this);
    QVBoxLayout* const layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QHBoxLayout* const bars = new QHBoxLayout;
    bars->setContentsMargins(0, 0, 0, 0);
    bars->setSpacing(0);
    if (playback) {
        bars->addWidget(playback);
        // The compact playback overflow has its own label and participates in Tab navigation.
        if (auto* const more = playback->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"), Qt::FindDirectChildrenOnly)) {
            more->setAccessibleName(tr("More Playback Controls"));
            more->setToolTip(tr("More Playback Controls"));
            more->setFocusPolicy(Qt::StrongFocus);
        }
    }
    if (own) {
        own->setIconSize(QSize(22, 22));
        bars->addWidget(own, 1);
    }
    layout->addLayout(bars);
    layout->addWidget(m_timeline, 1);
    addView(tr("Timeline"), QStringLiteral("TimelineDock"), panel, Qt::BottomDockWidgetArea);
}

void MainWindow::refreshViewTabs()
{
    m_tabsStale = false;
    for (ViewTitleBar* bar : std::as_const(m_titleBars))
        bar->refresh();
    placeCollapseArrows();
}
