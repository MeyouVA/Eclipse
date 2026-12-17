// Eclipse - Layer Properties: Art Position, where the art of the current drawing sits in its layer.
#include "animation/ui/panels/LayerPanel.h"

#include <cmath>

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>

#include "canvas/Canvas.h"
#include "model/document/Commands.h"

namespace {

Drawing const* drawingOf(Scene const& scene, int layer, int frame)
{
    if (layer < 0 || layer >= scene.layers.size() || !scene.layers[layer].holdsDrawings())
        return nullptr;
    int const index = scene.layers[layer].drawingAt(frame);
    return index == Layer::kNoDrawing || index < 0 || index >= scene.layers[layer].drawings.size() ? nullptr : &scene.layers[layer].drawings[index];
}

} // namespace

LayerPanel::~LayerPanel()
{
    // Its boxes, going, must not edit the document or refresh a form that is half gone.
    disconnect(m_document, nullptr, this, nullptr);
    if (m_canvas)
        disconnect(m_canvas, nullptr, this, nullptr);
    for (QObject* child : findChildren<QObject*>())
        child->blockSignals(true);
    for (QDoubleSpinBox* box : findChildren<QDoubleSpinBox*>())
        box->removeEventFilter(this);
}

void LayerPanel::buildArtPosition()
{
    m_artPosition = new QWidget(this);
    m_artPosition->setObjectName(QStringLiteral("LayerArtPosition"));
    m_artPosition->setToolTip(tr("Where the art itself is in the layer (its centre): what is selected, or with nothing selected all of this drawing.\n"
                                 "Moving art with the Select tool changes this, not the layer's Position. Type a number to move the art there."));
    QHBoxLayout* const row = new QHBoxLayout(m_artPosition);
    row->setContentsMargins(0, 0, 0, 0);
    m_artX = number(-100000, 100000, 1.0, 2);
    m_artX->setObjectName(QStringLiteral("LayerArtX"));
    m_artY = number(-100000, 100000, 1.0, 2);
    m_artY->setObjectName(QStringLiteral("LayerArtY"));
    m_artWhat = new QLabel(m_artPosition);
    m_artWhat->setObjectName(QStringLiteral("LayerArtWhat"));
    m_artWhat->setEnabled(false);
    row->addWidget(new QLabel(tr("X"), m_artPosition));
    row->addWidget(m_artX, 1);
    row->addWidget(new QLabel(tr("Y"), m_artPosition));
    row->addWidget(m_artY, 1);
    row->addWidget(m_artWhat);
    m_form->addRow(tr("Art Position"), m_artPosition);
    for (QDoubleSpinBox* box : {m_artX, m_artY})
        connect(box, &QDoubleSpinBox::valueChanged, this, &LayerPanel::applyArtPosition);
    m_form->setRowVisible(m_artPosition, false);
}

void LayerPanel::setCanvas(Canvas* canvas)
{
    if (m_canvas)
        disconnect(m_canvas, nullptr, this, nullptr);
    m_canvas = canvas;
    if (canvas) {
        connect(canvas, &Canvas::selectionChanged, this, &LayerPanel::refreshArtPosition);
        connect(canvas, &Canvas::artChanged, this, &LayerPanel::refreshArtPosition);
    }
    refreshArtPosition();
}

void LayerPanel::refreshArtPosition()
{
    if (!m_artPosition)
        return;
    Drawing const* const d = drawingOf(m_document->scene(), m_layer, m_frame);
    m_form->setRowVisible(m_artPosition, d != nullptr);
    if (!d)
        return;
    bool const here = m_canvas && m_canvas->currentLayer() == m_layer && m_canvas->currentFrame() == m_frame;
    QRectF const selected = here ? m_canvas->selectionRect() : QRectF();
    bool const chosen = !selected.isNull();
    QRectF const box = chosen ? selected : d->bounds();
    QSignalBlocker const blockX(m_artX), blockY(m_artY);
    m_artX->setValue(box.center().x());
    m_artY->setValue(box.center().y());
    m_artWhat->setText(chosen ? tr("selected") : tr("all"));
    bool const any = !box.isNull() || chosen;
    m_artX->setEnabled(any);
    m_artY->setEnabled(any);
}

void LayerPanel::applyArtPosition()
{
    Drawing const* const d = drawingOf(m_document->scene(), m_layer, m_frame);
    if (!d)
        return;
    bool const here = m_canvas && m_canvas->currentLayer() == m_layer && m_canvas->currentFrame() == m_frame;
    QRectF const selected = here ? m_canvas->selectionRect() : QRectF();
    QRectF const box = selected.isNull() ? d->bounds() : selected;
    QPointF const by = QPointF(m_artX->value(), m_artY->value()) - box.center();
    if (box.isNull() || (std::abs(by.x()) < 1e-9 && std::abs(by.y()) < 1e-9))
        return;
    if (!selected.isNull()) {
        m_canvas->moveSelectionBy(by, tr("Move"));
        return;
    }
    if (m_canvas && here && !m_canvas->canEditCurrentDrawing()) {
        emit message(tr("This drawing cannot be changed here (its layer may be locked)."));
        refreshArtPosition();
        return;
    }
    Drawing moved = *d;
    QTransform const shift = QTransform::fromTranslate(by.x(), by.y());
    for (Picture& picture : moved.pictures)
        picture.transform(shift);
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        for (Stroke& stroke : moved.strokesOf(sheet))
            stroke.transform(shift);
        for (Fill& fill : moved.fillsOf(sheet))
            fill.transform(shift);
    }
    m_document->setDrawing(m_layer, m_frame, moved, tr("Move Art"));
}
