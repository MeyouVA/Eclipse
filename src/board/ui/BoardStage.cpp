#include "board/ui/BoardStage.h"
#include "actions/theme/Theme.h"
#include "actions/widgets/ElidedLabel.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPreview.h"
#include "board/model/BoardDocument.h"
#include "model/document/Commands.h"
#include "canvas/NumberScrub.h"
#include "canvas/SnapControls.h"

#include <QAction>
#include <QApplication>
#include <QScopedValueRollback>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QToolTip>
#include <cmath>
#include <QPainter>
#include <QToolBar>
#include <QStackedLayout>
#include <QTimer>
#include <QVBoxLayout>

namespace {
QColor const stagePaper(238, 238, 238);

// Passive text consumes only the space left by the toolbar's actual commands.
class StageFooterStatus final : public QWidget {
public:
    using QWidget::QWidget;
    QSize minimumSizeHint() const override { return {0, QWidget::minimumSizeHint().height()}; }
    QSize sizeHint() const override { return {0, QWidget::sizeHint().height()}; }
};

class StageInkSwatch final : public QLabel {
public:
    explicit StageInkSwatch(QWidget* parent) : QLabel(parent) { setFixedSize(26, 16); }

    void setColour(QColor const& colour)
    {
        if (m_colour == colour)
            return;
        m_colour = colour;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        QRect const patch = rect().adjusted(1, 1, -1, -1);
        painter.setClipRect(patch);
        constexpr int tile = 7;
        for (int y = 0; y < patch.height(); y += tile)
            for (int x = 0; x < patch.width(); x += tile)
                painter.fillRect(patch.x() + x, patch.y() + y, tile, tile,
                    (x + y) / tile % 2 ? QColor(200, 200, 200) : QColor(Qt::white));
        painter.fillRect(patch, m_colour);
        painter.setClipping(false);
        painter.setPen(palette().mid().color());
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }

private:
    QColor m_colour = Qt::black;
};

void dismissLabelHelp(QWidget const& label)
{
    if (!label.toolTip().isEmpty() && label.toolTip() == QToolTip::text())
        QToolTip::hideText();
}
}

Scene boardPanelScene(BoardProject const& project, int shot, int panel, BoardCameraPose const& camera)
{
    Scene scene;
    scene.width = project.width;
    scene.height = project.height;
    scene.fps = project.fps;
    scene.background = stagePaper;
    scene.setFrameCount(1);
    scene.layers.clear();
    if (shot < 0 || shot >= project.shots.size() || panel < 0 || panel >= project.shots[shot].panels.size())
        return scene;
    auto const& layers = project.shots[shot].panels[panel].layers;
    for (auto it = layers.crbegin(); it != layers.crend(); ++it) {
        int const index = scene.addLayer(it->name);
        Layer& layer = scene.layers[index];
        layer.visible = it->visible;
        layer.locked = it->locked;
        layer.bitmap = it->kind == BoardLayer::Kind::Bitmap;
        if (layer.bitmap)
            layer.bitmapArt = (1 << Drawing::SheetCount) - 1;
        layer.drawings = {it->drawing};
        layer.cells[0] = 0;
    }
    if (camera != BoardCameraPose{}) {
        int const index = scene.addLayer(QStringLiteral("Camera"), -1, Layer::Camera);
        Layer& lens = scene.layers[index];
        lens.pivot = QPointF(scene.width / 2.0, scene.height / 2.0);
        lens.setKey(0, boardCameraLayerPose(camera));
    }
    return scene;
}

BoardStage::BoardStage(BoardDocument* document, QWidget* parent)
    : QWidget(parent), m_board(document), m_scratch(new Document),
      m_canvas(new BoardCameraCanvas(m_scratch, this)), m_preview(new BoardPreview(this)), m_stack(new QStackedLayout),
      m_viewBar(new QToolBar(this)), m_zoomLabel(new QLabel(this)), m_viewLabel(new ElidedLabel(this)),
      m_title(new QLabel(tr("Stage View"), this)), m_viewMenu(new QToolButton(this)), m_layerLabel(new ElidedLabel(this)),
      m_toolLabel(new ElidedLabel(this)), m_editPosition(new ElidedLabel(this)),
      m_previewPosition(new ElidedLabel(this))
{
    m_scratch->QObject::setParent(m_canvas);
    m_scratch->setUndoLevels(1);
    m_canvas->setObjectName(QStringLiteral("BoardStageCanvas"));
    m_canvas->setAcceptDrops(false);
    m_canvas->setBackdrop(stagePaper);
    m_title->setObjectName(QStringLiteral("BoardStageTitle"));
    m_title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_title->setFixedHeight(22);
    m_title->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_editPosition->setObjectName(QStringLiteral("BoardStageEditPosition"));
    m_editPosition->installEventFilter(this);
    m_previewPosition->setObjectName(QStringLiteral("BoardStagePreviewPosition"));
    for (auto* position : {m_editPosition, m_previewPosition}) {
        position->setTextFormat(Qt::PlainText);
        position->setWidthMode(ElidedLabel::WidthMode::Readout);
        position->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        position->setFixedHeight(m_title->height());
        position->setContentsMargins(0, 0, 8, 0);
    }
    m_previewPosition->hide();
    m_viewMenu->setObjectName(QStringLiteral("BoardStageMenu"));
    m_viewMenu->setText(QString(QChar(0x2026)));
    m_viewMenu->setAccessibleName(tr("Stage View options"));
    for (auto* label : {m_viewLabel, m_layerLabel, m_toolLabel}) {
        label->setTextFormat(Qt::PlainText);
        label->setWidthMode(ElidedLabel::WidthMode::Readout);
    }
    m_viewLabel->hide();
    m_layerLabel->hide();
    m_toolLabel->setFullText(tr("Brush"));
    m_viewMenu->setAutoRaise(true);
    Theme::face(*m_viewMenu, "misc/more", 14);
    m_viewMenu->setPopupMode(QToolButton::InstantPopup);
    m_viewMenu->installEventFilter(this);
    auto* heading = new QHBoxLayout;
    auto* snapping = new SnapControls(m_canvas, this);
    snapping->setButtonIconSize(QSize(16, 16));
    snapping->keepCanvasTextFocusOnClick();
    heading->addWidget(m_title);
    heading->addWidget(m_editPosition, 1);
    heading->addWidget(m_previewPosition, 1);
    heading->addWidget(snapping);
    heading->addWidget(m_viewMenu);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);
    layout->addLayout(heading);
    layout->addLayout(m_stack, 1);
    m_viewBar->setIconSize(QSize(16, 16));
    m_viewBar->setObjectName(QStringLiteral("BoardStageFooter"));
    layout->addWidget(m_viewBar);
    m_stack->addWidget(m_canvas);
    m_stack->addWidget(m_preview);
    connect(m_stack, &QStackedLayout::currentChanged, m_title, [this](int index) {
        bool const previewing = m_stack->widget(index) == m_preview;
        if (previewing)
            dismissLabelHelp(*m_editPosition);
        m_editPosition->setVisible(!previewing);
        m_previewPosition->setVisible(previewing);
        updateViewLabels();
        emit editViewAvailableChanged(editingViewShown());
    });
    connect(qApp, &QApplication::focusChanged, this, [this] { update(); });
    connect(m_scratch->undoStack(), &QUndoStack::indexChanged, this, &BoardStage::captureArtwork);
    connect(m_canvas, &Canvas::textEntryOpened, this, [this] {
        m_textSource = TextSource{m_panel, m_layer, m_scratchScene};
    });
    connect(m_canvas, &Canvas::colourPicked, m_canvas, [canvas = m_canvas](int, QColor const& colour) {
        if (colour.isValid()) {
            // The Stage has no project palette: keep the sampled colour itself, not its swatch number.
            canvas->setSwatch(Scene::kNoSwatch);
            canvas->setStrokeInkColour(colour);
        }
    });
    connect(m_board, &BoardDocument::projectAboutToReset, m_canvas, [canvas = m_canvas] {
        canvas->setStrokeInkColour(Qt::black);
    });
    connect(m_canvas, &Canvas::message, this, &BoardStage::message);
    connect(m_canvas, &Canvas::zoomChanged, this, &BoardStage::updateViewLabels);
    connect(m_canvas, &BoardCameraCanvas::cameraEdited, this, [this](BoardCameraPose const& pose) {
        m_board->setCameraKey(m_panel.first, m_panel.second, m_frame, pose);
    });
    showPanel(-1, -1, -1, false);
}

bool BoardStage::event(QEvent* event)
{
    bool const handled = QWidget::event(event);
    if (event->type() == QEvent::Show || event->type() == QEvent::Hide)
        emit editViewAvailableChanged(editingViewShown());
    return handled;
}

bool BoardStage::editingViewShown() const
{
    return isVisible() && m_stack->currentWidget() == m_canvas;
}

bool BoardStage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_viewMenu && event->type() == QEvent::ShortcutOverride && m_viewMenu->menu()
        && m_viewMenu->hasFocus() && m_viewMenu->isEnabled() && !m_viewMenu->visibleRegion().isEmpty()
        && !QApplication::activePopupWidget() && !QApplication::activeModalWidget()) {
        auto const* key = static_cast<QKeyEvent const*>(event);
        if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
            // Let Space open the focused Stage options before a project shortcut can use it.
            event->accept();
            return true;
        }
    }
    if (watched == m_editPosition && m_stack->currentWidget() == m_canvas
        && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange))
        updateEditPosition();
    return QWidget::eventFilter(watched, event);
}

void BoardStage::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    QWidget const* focused = QApplication::focusWidget();
    painter.setPen(focused && (focused == this || isAncestorOf(focused)) ? palette().highlight().color() : palette().mid().color());
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

void BoardStage::setViewActions(QList<QAction*> const& actions)
{
    for (auto* action : actions)
        if (action)
            m_viewBar->addAction(action);
    auto makeRow = [](QWidget* parent) {
        auto* row = new QHBoxLayout(parent);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(0);
        return row;
    };
    auto* status = new StageFooterStatus(m_viewBar);
    status->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* statusRow = makeRow(status);
    auto* details = new QWidget(status);
    details->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* detailsRow = makeRow(details);

    m_zoomLabel->setContentsMargins(8, 0, 8, 0);
    statusRow->addWidget(m_zoomLabel);
    statusRow->addWidget(details, 1);
    m_viewLabel->setObjectName(QStringLiteral("BoardStageViewLabel"));
    m_viewLabel->setContentsMargins(4, 0, 8, 0);
    detailsRow->addWidget(m_viewLabel);
    m_layerLabel->setContentsMargins(8, 0, 8, 0);
    detailsRow->addWidget(m_layerLabel, 1);
    m_toolLabel->setContentsMargins(8, 0, 12, 0);
    detailsRow->addWidget(m_toolLabel);
    m_viewBar->addWidget(status);
    updateViewLabels();
}

void BoardStage::showPanel(int shot, int panel, int layer, bool resetView)
{
    QScopedValueRollback<bool> const guard(m_loading, true);
    ++m_scratchScene;
    m_panel = {shot, panel};
    Scene const scene = boardPanelScene(m_board->project(), shot, panel);
    m_scratch->reset(scene);
    m_canvas->clearSelection();
    m_canvas->setEnabled(m_board->panel(shot, panel) != nullptr);
    chooseLayer(layer);
    setCameraFrame(0);
    if (m_stack->currentWidget() == m_canvas)
        updateViewLabels();
    if (resetView)
        QTimer::singleShot(0, m_canvas, [this] { fit(); });
}

bool BoardStage::commitTextForPanel(int shot, int panel)
{
    if (!m_canvas->textEntryActive())
        return true;
    // The normal Stage save callback still sees the old panel, old artwork and layer.
    return textLayerForPanel(shot, panel) >= 0 && m_canvas->commitTextEntry();
}

int BoardStage::textLayerForPanel(int shot, int panel) const
{
    // A reused layer number alone does not identify the editor's artwork.
    auto const address = qMakePair(shot, panel);
    auto const* old = m_board->panel(shot, panel);
    if (m_loading || m_writing || !m_textSource || !old || address != m_panel
        || m_textSource->panel != address || m_textSource->scene != m_scratchScene
        || m_textSource->layer != m_layer || m_layer < 0 || m_layer >= old->layers.size()
        || old->layers[m_layer].locked)
        return -1;
    auto const& layers = m_scratch->scene().layers;
    int const mapped = int(layers.size()) - 1 - m_layer;
    if (layers.size() != old->layers.size() || mapped < 0
        || m_canvas->currentLayer() != mapped || m_canvas->currentFrame() != 0)
        return -1;
    return m_layer;
}

void BoardStage::chooseLayer(int layer)
{
    m_layer = layer;
    int const mapped = layer < 0 ? -1 : int(m_scratch->scene().layers.size()) - 1 - layer;
    m_canvas->setCurrentCell(mapped, 0);
    QString const layerName = mapped < 0 ? QString() : m_scratch->scene().layers[mapped].name;
    if (m_layerLabel->fullText() != layerName) {
        dismissLabelHelp(*m_layerLabel);
        QString const tip = layerName.isEmpty() ? QString() : QStringLiteral("<qt>%1</qt>").arg(layerName.toHtmlEscaped());
        m_layerLabel->setFullText(layerName, tip);
        m_layerLabel->setVisible(!layerName.isEmpty());
    }
    updateFooterHelp();
}

void BoardStage::captureArtwork()
{
    int const layer = m_layer;
    if (m_loading || layer < 0 || m_panel.first < 0 || !m_scratch->undoStack()->canUndo())
        return;
    auto const& layers = m_scratch->scene().layers;
    int const index = int(layers.size()) - 1 - layer;
    if (index < 0 || index >= layers.size())
        return;
    auto const& drawnLayer = layers[index];
    int const drawing = drawnLayer.drawingAt(0);
    QScopedValueRollback<bool> const guard(m_writing, true);
    if (!m_board->setLayerDrawing(m_panel.first, m_panel.second, layer,
            drawing == Layer::kNoDrawing ? Drawing{} : drawnLayer.drawings[drawing],
            m_scratch->undoStack()->undoText()))
        emit message(tr("This artwork could not be stored in the panel."));
}

void BoardStage::chooseTool(QString const& tool)
{
    bool const camera = tool == QLatin1String("camera");
    if (camera)
        m_canvas->setTool(Canvas::Hand);
    m_canvas->setCameraTool(camera);
    if (camera) {
        m_canvas->setFocus();
        return;
    }
    static const QHash<QString, Canvas::Tool> tools{{QStringLiteral("select"), Canvas::Select},
        {QStringLiteral("brush"), Canvas::Brush}, {QStringLiteral("pencil"), Canvas::Pencil},
        {QStringLiteral("eraser"), Canvas::Eraser}, {QStringLiteral("paint"), Canvas::Paint},
        {QStringLiteral("hand"), Canvas::Hand}, {QStringLiteral("zoom"), Canvas::Zoom},
        {QStringLiteral("contour"), Canvas::ContourEditor},
        {QStringLiteral("pencileditor"), Canvas::PencilEditor},
        {QStringLiteral("pencilretouch"), Canvas::PencilRetouch},
        {QStringLiteral("cutter"), Canvas::Cutter},
        {QStringLiteral("perspective"), Canvas::Perspective},
        {QStringLiteral("stamp"), Canvas::Stamp},
        {QStringLiteral("text"), Canvas::Text},
        {QStringLiteral("rectangle"), Canvas::Rectangle},
        {QStringLiteral("ellipse"), Canvas::Ellipse},
        {QStringLiteral("line"), Canvas::Line},
        {QStringLiteral("polyline"), Canvas::Polyline},
        {QStringLiteral("paintunpainted"), Canvas::PaintUnpainted},
        {QStringLiteral("unpaint"), Canvas::Unpaint},
        {QStringLiteral("closegap"), Canvas::CloseGap},
        {QStringLiteral("gradient"), Canvas::EditGradient},
        {QStringLiteral("dropper"), Canvas::Dropper},
        {QStringLiteral("rotateview"), Canvas::RotateView}};
    auto const found = tools.constFind(tool);
    if (found != tools.constEnd()) {
        m_canvas->setTool(*found);
        if (m_canvas->isEnabled())
            m_canvas->setFocus();
    }
}

void BoardStage::setViewMenuActions(QList<QAction*> const& editActions, QList<QAction*> const& otherActions)
{
    auto* menu = new QMenu(m_viewMenu);
    auto add = [menu](QAction* action) {
        if (action)
            menu->addAction(action);
        else
            menu->addSeparator();
    };
    // These same commands also appear in View and in the toolbars. They
    // control the edit canvas, not the independently fitted preview.
    for (auto* action : editActions) {
        add(action);
        if (action) {
            action->setEnabled(editingViewShown());
            connect(this, &BoardStage::editViewAvailableChanged, action, &QAction::setEnabled);
        }
    }
    menu->addSeparator();
    for (auto* action : otherActions)
        add(action);
    m_viewMenu->setMenu(menu);
}

bool BoardStage::viewCommand(QString const& command)
{
    if (command == QLatin1String("rotate-cw"))
        m_canvas->rotateView(15.0);
    else if (command == QLatin1String("rotate-ccw"))
        m_canvas->rotateView(-15.0);
    else if (command == QLatin1String("reset-rotation"))
        m_canvas->onActionResetRotation();
    else if (command == QLatin1String("reset-zoom"))
        m_canvas->setZoomPercent(100.0);
    else if (command == QLatin1String("reset-pan"))
        m_canvas->onActionResetPan();
    else if (command == QLatin1String("reset-view")) {
        m_canvas->onActionMirrorView(false);
        m_canvas->fitToWindow();
    } else if (command == QLatin1String("frame-selection"))
        m_canvas->onActionFrameSelection();
    else
        return false;
    updateViewLabels();
    emit viewChanged();
    return true;
}

void BoardStage::setMirrored(bool mirrored)
{
    if (m_canvas->viewMirrored() == mirrored)
        return;
    m_canvas->onActionMirrorView(mirrored);
    updateViewLabels();
    emit viewChanged();
}

bool BoardStage::mirrored() const { return m_canvas->viewMirrored(); }

BoardView BoardStage::view() const
{
    BoardView view;
    view.shot = std::max(0, m_panel.first);
    view.panel = std::max(0, m_panel.second);
    view.fitted = m_canvas->viewFitted();
    view.rotation = m_canvas->viewRotation();
    view.mirror = m_canvas->viewMirrored();
    if (!view.fitted) {
        view.zoom = m_canvas->viewZoom();
        view.centre = m_canvas->viewCentre();
    }
    return view;
}

void BoardStage::applyView(BoardView const& view)
{
    m_canvas->onActionMirrorView(false);
    m_canvas->fitToWindow();
    if (view.fitted) {
        if (view.rotation != 0.0)
            m_canvas->rotateView(view.rotation);
        if (view.mirror)
            m_canvas->onActionMirrorView(true);
    } else {
        m_canvas->showView(view.zoom, view.rotation, view.mirror, view.centre);
    }
    updateViewLabels();
    emit viewChanged();
}

void BoardStage::focusView(bool editing)
{
    if (!editing) {
        // Showing Stage during playback must not uncover the editor between ticks.
        if (m_stack->currentWidget() == m_preview)
            m_preview->setFocus(Qt::OtherFocusReason);
        return;
    }

    hidePreview();
    auto* const editor = m_canvas->textEntryEditor();
    if (editor && editor->isVisible() && editor->isEnabled()
        && textLayerForPanel(m_panel.first, m_panel.second) >= 0) {
        editor->setFocus(Qt::OtherFocusReason);
        return;
    }
    m_canvas->setFocus(Qt::OtherFocusReason);
}

void BoardStage::updateViewHelp(QString const& help)
{
    QString const titleHelp = m_stack->currentWidget() == m_canvas && m_board->path().isEmpty()
        ? tr("Choose File > New Project or File > Open Project.")
        : help;
    if (m_title->toolTip() == titleHelp && m_zoomLabel->toolTip() == help)
        return;
    dismissLabelHelp(*m_title);
    m_title->setToolTip(titleHelp);
    m_title->setAccessibleDescription(titleHelp);
    m_zoomLabel->setToolTip(help);
    m_zoomLabel->setAccessibleDescription(help);
}

void BoardStage::updateFooterHelp()
{
    QStringList context;
    if (!m_layerLabel->fullText().isEmpty())
        context << tr("Drawing layer: %1").arg(m_layerLabel->fullText());
    if (!m_board->path().isEmpty() && !m_toolLabel->fullText().isEmpty())
        context << tr("Drawing tool: %1").arg(m_toolLabel->fullText());
    QString const description = context.join(u'\n');
    QString const base = tr("Stage View options: navigation, panel visibility and camera guides");
    QString const tip = description.isEmpty() ? base : QStringLiteral("<qt>%1<br>%2</qt>")
        .arg(base.toHtmlEscaped(), description.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>")));
    if (tip != m_viewMenu->toolTip()) {
        dismissLabelHelp(*m_viewMenu);
        m_viewMenu->setToolTip(tip);
        m_viewMenu->setAccessibleDescription(description);
    }
}

void BoardStage::updateViewLabels()
{
    if (m_stack->currentWidget() == m_preview) {
        m_title->setText(tr("Stage Preview"));
        QString text, name, help;
        switch (m_previewReason) {
        case PreviewReason::Dissolve:
            text = tr("Dissolve");
            name = tr("Fitted dissolve preview");
            help = tr("Advance past the dissolve or choose a drawing tool to return to editing.");
            break;
        case PreviewReason::Camera:
            text = tr("Camera");
            name = tr("Fitted Camera Preview");
            help = tr("Turn off Preview Through Camera to return to editing.");
            break;
        case PreviewReason::Playback:
            text = tr("Playing");
            name = tr("Fitted playback");
            help = tr("Stop playback to return to editing. Choosing Preview Through Camera stops playback and keeps Camera Preview open.");
            break;
        case PreviewReason::PlaybackWithCamera:
            text = tr("Playing");
            name = tr("Fitted playback with Camera Preview on");
            help = tr("Stopping playback leaves Camera Preview open. Turn off Preview Through Camera to stop playback and return to editing.");
            break;
        }
        m_zoomLabel->setText(text);
        m_zoomLabel->setAccessibleName(name);
        m_viewLabel->setFullText({});
        m_viewLabel->hide();
        updateViewHelp(help);
        return;
    }

    m_title->setText(m_board->path().isEmpty() ? tr("No project open") : tr("Stage View"));
    updateViewHelp({});
    double const zoom = m_canvas->zoomPercent();
    m_zoomLabel->setText(tr("%1%").arg(zoom < 2.0 ? QLocale().toString(zoom, 'f', 1) : QString::number(qRound(zoom))));
    m_zoomLabel->setAccessibleName({});
    QStringList parts;
    double const turn = m_canvas->viewRotation();
    if (std::abs(turn) > 1e-6)
        parts << tr("%1°").arg(QLocale().toString(turn, 'f', std::abs(turn - std::round(turn)) < 1e-6 ? 0 : 1));
    if (m_canvas->viewMirrored())
        parts << tr("Flipped");
    QString const orientation = parts.join(QStringLiteral("  "));
    if (m_viewLabel->fullText() != orientation) {
        m_viewLabel->setFullText(orientation);
        m_viewLabel->setVisible(!orientation.isEmpty());
    }
}

void BoardStage::fit()
{
    m_canvas->fitToWindow();
    updateViewLabels();
    emit viewChanged();
}
void BoardStage::zoom(bool in) { m_canvas->zoomBy(in ? 1.25 : 0.8); }
void BoardStage::setToolLabel(QString const& text)
{
    if (m_toolLabel->fullText() == text)
        return;
    dismissLabelHelp(*m_toolLabel);
    m_toolLabel->setFullText(text);
    updateFooterHelp();
}

QWidget* BoardStage::createToolProperties(QWidget* parent)
{
    auto* panel = new QWidget(parent);
    auto* form = new QFormLayout(panel);
    auto* width = new QDoubleSpinBox(panel);
    NumberScrub::attach(width);
    width->setRange(0.1, 512.0);
    width->setDecimals(1);
    width->setValue(m_canvas->brushWidth());
    form->addRow(tr("Stroke width"), width);
    connect(width, &QDoubleSpinBox::valueChanged, m_canvas, [this](double value) { m_canvas->setBrushWidth(value); });

    // Span the form: the passive readout must not change the width field or the Inspector minimum.
    auto* inkRow = new QWidget(panel);
    inkRow->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* inkLayout = new QHBoxLayout(inkRow);
    inkLayout->setContentsMargins(0, 0, 0, 0);
    auto* inkLabel = new ElidedLabel(inkRow);
    inkLabel->setTextFormat(Qt::PlainText);
    inkLabel->setWidthMode(ElidedLabel::WidthMode::Readout);
    inkLabel->setFullText(tr("Stroke ink"));
    auto* swatch = new StageInkSwatch(inkRow);
    swatch->setObjectName(QStringLiteral("BoardStrokeInkSwatch"));
    swatch->setAccessibleName(tr("Stroke ink"));
    auto* opacity = new QLabel(inkRow);
    opacity->setObjectName(QStringLiteral("BoardStrokeInkOpacity"));
    opacity->setTextFormat(Qt::PlainText);
    inkLayout->addWidget(inkLabel);
    inkLayout->addWidget(swatch);
    inkLayout->addWidget(opacity);
    inkLayout->addStretch(1);
    form->addRow(inkRow);

    auto const updateInk = [this, inkRow, swatch, opacity] {
        bool const shown = m_canvas->tool() == Canvas::Pencil || m_canvas->tool() == Canvas::Brush;
        if (!shown) {
            dismissLabelHelp(*swatch);
            dismissLabelHelp(*opacity);
        } else {
            QColor const colour = m_canvas->strokeInkColour();
            int const alpha = colour.alpha();
            QString const percent = tr("%1%").arg(QLocale().toString(100.0 * alpha / 255.0, 'f', alpha == 0 || alpha == 255 ? 0 : 1));
            QString const help = tr("Stroke ink: %1. Alpha %2/255 (%3 opacity).")
                .arg(colour.name(QColor::HexRgb).toUpper(), QString::number(alpha), percent);
            swatch->setColour(colour);
            opacity->setText(percent);
            for (QLabel* const part : {static_cast<QLabel*>(swatch), opacity})
                if (part->toolTip() != help) {
                    dismissLabelHelp(*part);
                    part->setToolTip(help);
                    part->setAccessibleDescription(help);
                }
        }
        inkRow->setVisible(shown);
    };
    connect(m_canvas, &Canvas::toolChanged, panel, updateInk);
    connect(m_canvas, &BoardCameraCanvas::strokeInkColourChanged, panel, updateInk);
    updateInk();
    return panel;
}

void BoardStage::showPreview(QPair<int, int> panel, int frame, int projectFrame, QPair<int, int> previous, double mix,
    PreviewReason reason)
{
    bool const samePage = m_stack->currentWidget() == m_preview;
    bool const reasonChanged = m_previewReason != reason;
    m_previewReason = reason;
    auto const& project = m_board->project();
    m_preview->showFrame(project, panel, frame, previous, mix);
    QString const number = tr("Frame %1").arg(BoardFrameNumbers::display(project.startFrame, projectFrame));
    QStringList location{number, tr("Scene %1, Panel %2").arg(panel.first + 1).arg(panel.second + 1)};
    auto const& shot = project.shots[panel.first];
    QString const panelName = shot.panels[panel.second].name.simplified();
    QString const sceneName = shot.name.simplified();
    if (!panelName.isEmpty())
        location.append(panelName);
    if (!sceneName.isEmpty())
        location.append(sceneName);
    QString const full = location.join(QStringLiteral("  \u00b7  "));
    if (full != m_previewPosition->fullText()) {
        QString const help = QStringLiteral("<qt>%1</qt>").arg(full.toHtmlEscaped());
        m_previewPosition->setFullText(full, help, number);
    }
    if (!samePage)
        m_stack->setCurrentWidget(m_preview);
    else if (reasonChanged)
        updateViewLabels();
}

void BoardStage::hidePreview()
{
    if (m_stack->currentWidget() != m_canvas) {
        updateEditPosition();
        m_stack->setCurrentWidget(m_canvas);
    }
    if (!m_previewPosition->fullText().isEmpty())
        m_previewPosition->setFullText({});
    m_preview->clear();
}

void BoardStage::updateEditPosition()
{
    QString number, location, shown, help;
    auto const* panel = m_board->panel(m_panel.first, m_panel.second);
    if (panel && m_projectFrame >= 0) {
        QString const digits = QString::number(BoardFrameNumbers::display(m_board->project().startFrame, m_projectFrame));
        number = tr("Project frame %1").arg(digits);
        QString const scope = tr("Scene %1, Panel %2").arg(m_panel.first + 1).arg(m_panel.second + 1);
        location = number + QStringLiteral("  \u00b7  ") + scope;
        help = number + QLatin1Char('\n') + scope + QLatin1Char('\n')
            + tr("Panel frame %1 of %2").arg(m_frame + 1).arg(panel->length);

        // Keep the whole frame number; only the surrounding words yield space in a narrow Stage.
        QFontMetrics const metrics = m_editPosition->fontMetrics();
        int const room = m_editPosition->contentsRect().width() - 2 * m_editPosition->margin();
        QString const ellipsis(QChar(0x2026));
        QString const compact = tr("Proj. fr. %1").arg(digits);
        if (metrics.horizontalAdvance(location) <= room || metrics.horizontalAdvance(number + ellipsis) <= room)
            shown = location;
        else if (metrics.horizontalAdvance(number) <= room)
            shown = number;
        else if (metrics.horizontalAdvance(compact) <= room)
            shown = compact;
        else
            shown = metrics.horizontalAdvance(digits) <= room ? digits : ellipsis;
    }
    if (shown != m_editPosition->fullText() || help != m_editPosition->accessibleDescription()) {
        if (help != m_editPosition->accessibleDescription())
            dismissLabelHelp(*m_editPosition);
        m_editPosition->setFullText(shown, help, shown == location ? number : shown);
        m_editPosition->setAccessibleName(location);
        m_editPosition->setAccessibleDescription(help);
    }
}

void BoardStage::setCameraFrame(int frame, int projectFrame)
{
    m_frame = frame;
    auto const* panel = m_board->panel(m_panel.first, m_panel.second);
    auto const& project = m_board->project();
    // While Preview is visible, remember the position but only update the edit readout on return.
    if (projectFrame >= 0 || !panel) {
        m_projectFrame = panel ? projectFrame : -1;
        if (m_stack->currentWidget() == m_canvas)
            updateEditPosition();
    }
    m_canvas->setCameraFrame(panel ? QSize(project.width, project.height) : QSize(),
                             panel ? BoardCamera::poseAt(panel->camera, frame) : BoardCameraPose{},
                             panel && !panel->camera.isEmpty(), frame);
}

void BoardStage::showCameraGuide(bool show) { m_canvas->setCameraGuide(show); }
bool BoardStage::cameraTool() const { return m_canvas->cameraTool(); }
