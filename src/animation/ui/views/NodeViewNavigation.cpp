// Eclipse - the Node View controls and viewport geometry.
#include "animation/ui/views/NodeView.h"
#include "actions/theme/InterfaceColours.h"
#include "animation/ui/window/ElidedLabel.h"
#include "model/document/Commands.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

void NodeView::createNavigation()
{
    m_navigation = new QWidget(this);
    m_navigation->setObjectName(QStringLiteral("NodeNavigation"));
    m_navigation->setAutoFillBackground(true);
    auto* const rows = new QVBoxLayout(m_navigation);
    rows->setContentsMargins(6, 4, 6, 4);
    rows->setSpacing(3);
    auto* const findRow = new QHBoxLayout;
    auto* const frameRow = new QHBoxLayout;
    findRow->setSpacing(4);
    frameRow->setSpacing(4);
    rows->addLayout(findRow);
    rows->addLayout(frameRow);

    auto button = [this](QHBoxLayout* row, char const* id, QString const& text, QString const& label, QString const& help) {
        auto* const item = new QToolButton(m_navigation);
        item->setObjectName(QString::fromLatin1(id));
        item->setText(text);
        item->setAccessibleName(label);
        item->setToolTip(help);
        item->setFocusPolicy(Qt::StrongFocus);
        row->addWidget(item);
        return item;
    };
    auto* const feedback = new ElidedLabel(m_navigation);
    feedback->setObjectName(QStringLiteral("NodeFindStatus"));
    feedback->setAlignment(Qt::AlignCenter);
    feedback->setTextFormat(Qt::PlainText);
    feedback->setIndent(0);
    feedback->setWidthMode(ElidedLabel::WidthMode::Readout);
    feedback->setMaximumWidth(72);
    feedback->hide();
    m_search = createFindField(m_navigation, feedback);
    findRow->addWidget(m_search, 1);
    findRow->addWidget(feedback);
    auto* const add = button(findRow, "NodeAddButton", tr("Add Node…"), tr("Add node"),
                             tr("Choose a new node to add. Press Enter while the graph has focus to add near the pointer."));
    connect(add, &QToolButton::clicked, this, [this] {
        showAddPicker(QPointF(width() / 2.0, (height() - m_navigation->height()) / 2.0));
    });
    m_frameAll = button(frameRow, "NodeFrameAllButton", tr("Frame All"), tr("Frame all nodes"), tr("Fit the nodes at this level into view."));
    m_frameSelection = button(frameRow, "NodeFrameSelectionButton", tr("Frame Selection"), tr("Frame selected nodes"),
                              tr("Bring the selected nodes into view without moving them."));
    frameRow->addStretch(1);
    auto* const out = button(frameRow, "NodeZoomOutButton", QStringLiteral("−"), tr("Zoom out"), tr("Zoom out about the centre of the graph."));
    m_zoomReset = button(frameRow, "NodeZoomResetButton", QString(), tr("Actual size"), tr("Set the graph zoom to 100%."));
    m_zoomReset->setMinimumWidth(m_zoomReset->fontMetrics().horizontalAdvance(tr("400%")) + 12);
    auto* const in = button(frameRow, "NodeZoomInButton", QStringLiteral("+"), tr("Zoom in"), tr("Zoom in about the centre of the graph."));
    connect(m_frameAll, &QToolButton::clicked, this, &NodeView::onActionResetView);
    connect(m_frameSelection, &QToolButton::clicked, this, &NodeView::onActionFrameSelection);
    connect(out, &QToolButton::clicked, this, &NodeView::onActionZoomOut);
    connect(m_zoomReset, &QToolButton::clicked, this, &NodeView::onActionResetZoom);
    connect(in, &QToolButton::clicked, this, &NodeView::onActionZoomIn);
    m_navigation->setAccessibleDescription(tr("Use the wheel to zoom at the pointer. Hold Space and drag to pan."));
    updateZoomReadout();
}

void NodeView::resizeEvent(QResizeEvent*)
{
    m_frameAll->setText(width() < 280 ? tr("All") : tr("Frame All"));
    m_frameSelection->setText(width() < 280 ? tr("Selection") : tr("Frame Selection"));
    int const tall = m_navigation->sizeHint().height();
    m_navigation->setGeometry(0, height() - tall, width(), tall);
}

void NodeView::updateZoomReadout()
{
    int const percent = qRound(m_zoom * 100.0);
    m_zoomReset->setText(tr("%1%").arg(percent));
    m_zoomReset->setAccessibleName(tr("Zoom %1 percent. Reset to actual size.").arg(percent));
}

void NodeView::restoreView(double zoom, QPointF pan)
{
    m_zoom = std::isfinite(zoom) ? std::clamp(zoom, kMinZoom, kMaxZoom) : 1.0;
    m_pan = pan;
    m_centred = true;
    updateZoomReadout();
    update();
}

void NodeView::zoomAround(QPointF anchor, double factor)
{
    double const zoom = std::clamp(m_zoom * factor, kMinZoom, kMaxZoom);
    restoreView(zoom, anchor - toGraph(anchor) * zoom);
}

void NodeView::zoomBy(double factor)
{
    zoomAround(QPointF(width() / 2.0, height() / 2.0), factor);
}

NodeView::GraphPlacement NodeView::graphPlacement(QSizeF size, double zoom, bool fitToView) const
{
    QPointF const centre(width() / 2.0, height() / 2.0);
    QRectF const path = graphMode() ? graphPathRect() : pathRect();
    double const bottom = std::max(1, height() - m_navigation->height());
    double const top = path.isEmpty() ? 0.0 : std::clamp(path.bottom(), 0.0, bottom - 1.0);
    QSizeF const projected = size * zoom;
    double const half = projected.height() / 2.0;
    bool const hitsControls = centre.y() - half < top || centre.y() + half >= bottom;
    // Keep the usual fit when it already clears the toolbar and group breadcrumb.
    if (fitToView && !hitsControls)
        return {centre, zoom};

    QRectF const graph(0, top, std::max(1, width()), bottom - top);
    QRectF const map = visibleNavigatorRect().intersected(graph);
    QRectF centred(QPointF(), projected);
    centred.moveCenter(centre);
    if (!hitsControls && !map.intersects(centred))
        return {centre, zoom};

    QList<QRectF> spaces{graph};
    if (!map.isEmpty()) {
        QRectF above = graph, below = graph, left = graph, right = graph;
        above.setBottom(map.top());
        below.setTop(map.bottom());
        left.setRight(map.left());
        right.setLeft(map.right());
        spaces = {above, below, left, right};
    }

    auto nearCentre = [](double want, double lo, double hi, double halfExtent) {
        return lo + halfExtent <= hi - halfExtent ? std::clamp(want, lo + halfExtent, hi - halfExtent)
                                                  : (lo + hi) / 2.0;
    };
    auto marginFor = [fitToView](double space, double extent) {
        double const margin = std::min(8.0, space / 4.0);
        return fitToView ? margin : std::min(margin, std::max(0.0, (space - extent) / 2.0));
    };
    double bestFit = -1.0, bestMove = 0.0;
    QPointF bestCentre = graph.center();
    for (QRectF const& space : spaces) {
        if (space.isEmpty())
            continue;
        double const xMargin = marginFor(space.width(), projected.width());
        double const yMargin = marginFor(space.height(), projected.height());
        QRectF const usable = space.adjusted(xMargin, yMargin, -xMargin, -yMargin);
        double const fit = std::min({zoom, usable.width() / std::max(1.0, size.width()),
                                    usable.height() / std::max(1.0, size.height())});
        // Centring only pans. If the selection outgrows the view, keep its centre reachable.
        double const scale = fitToView ? std::max(fit, kMinZoom) : zoom;
        QPointF const at(nearCentre(centre.x(), usable.left(), usable.right(), size.width() * scale / 2.0),
                         nearCentre(centre.y(), usable.top(), usable.bottom(), size.height() * scale / 2.0));
        double const move = std::hypot(at.x() - centre.x(), at.y() - centre.y());
        if (fit > bestFit || (fit == bestFit && move < bestMove)) {
            bestFit = fit;
            bestMove = move;
            bestCentre = at;
        }
    }
    return {bestCentre, fitToView ? std::max(bestFit, kMinZoom) : zoom};
}

void NodeView::fitBounds(QRectF bounds, double preferredZoom)
{
    double const margin = std::min(std::max(24, m_navigation->height() + 6), std::max(8, height() / 4));
    double const zoom = std::clamp(std::min({preferredZoom, std::max(1.0, width() - 32.0) / std::max(1.0, bounds.width()),
                                           std::max(1.0, height() - 2.0 * margin) / std::max(1.0, bounds.height())}),
                                   kMinZoom, kMaxZoom);
    auto const placement = graphPlacement(bounds.size(), zoom, true);
    restoreView(placement.zoom, placement.centre - bounds.center() * placement.zoom);
}

QRectF NodeView::nodeWithDetails(QRectF bounds, int thumb, double below) const
{
    QRectF details = bounds.adjusted(0, 0, 0, below);
    if (thumb > 0) {
        Scene const& scene = m_document->scene();
        double const wide = thumb * double(scene.width) / std::max(1.0, double(scene.height));
        details = details.united(QRectF(bounds.center().x() - wide / 2.0, bounds.top() - thumb - 8.0, wide, thumb));
    }
    return details;
}

QRectF NodeView::contentBounds() const
{
    Scene const& scene = m_document->scene();
    bool const wired = graphMode();
    QRectF all = wired ? QRectF() : graphBounds();
    if (wired) {
        for (GraphNode const& node : scene.graph.nodes) {
            if (node.group != m_graphGroup)
                continue;
            int const layer = node.kind == GraphNode::LayerNode ? scene.layerIndex(node.layer) : -1;
            auto const effects = layer >= 0 ? scene.layers[layer].effects.size() : 0;
            all = all.united(nodeWithDetails(QRectF(node.at, graphNodeSize(node)), node.thumb, effects ? 3.0 + double(effects) * 19.0 : 0.0));
        }
    } else {
        QVector<QPointF> const at = positions();
        for (int layer = 0; layer < scene.layers.size(); ++layer)
            if (nodeShown(layer))
                all = all.united(nodeWithDetails(QRectF(at[layer], QSizeF(kNodeWidth, kNodeHeight)), scene.layers[layer].nodeThumb,
                                                 double(scene.layers[layer].effects.size()) * 40.0));
    }
    for (Backdrop const& backdrop : backdrops())
        if (backdrop.group == (wired ? m_graphGroup : m_groupId))
            all = all.united(backdrop.rect);
    return all;
}

void NodeView::onActionResetView()
{
    QRectF const all = contentBounds();
    if (all.isEmpty())
        restoreView(1.0, QPointF(width() / 2.0, height() / 2.0));
    else
        fitBounds(all, graphMode() ? 1.5 : 1.0);
}

void NodeView::onActionFrameSelection()
{
    QRectF selected;
    for (int key : pickedKeys())
        selected = selected.united(nodeRectOf(key));
    if (selected.isEmpty()) {
        emit statusMessage(tr("Select nodes to frame them."));
        return;
    }
    fitBounds(QRectF(toGraph(selected.topLeft()), toGraph(selected.bottomRight())), std::max(1.0, m_zoom));
}

void NodeView::frameSearchResult(QRectF widgetBounds)
{
    if (!widgetBounds.isEmpty())
        fitBounds(QRectF(toGraph(widgetBounds.topLeft()), toGraph(widgetBounds.bottomRight())), std::max(0.75, m_zoom));
}

void NodeView::paintEmptyHint(QPainter& painter)
{
    if (m_printing || m_inLens || width() < 150 || height() < 160)
        return;
    Scene const& scene = m_document->scene();
    if (graphMode()) {
        for (GraphNode const& node : scene.graph.nodes)
            if (node.group == m_graphGroup && node.kind != GraphNode::GroupIn && node.kind != GraphNode::GroupOut)
                return;
    } else {
        for (int layer = 0; layer < scene.layers.size(); ++layer)
            if (nodeShown(layer))
                return;
    }
    QRectF const notice(14, 34, width() - 28.0, 48);
    painter.save();
    painter.setFont(font());
    QColor const ink = InterfaceColours::get("nodeBackground").lightness() < 128 ? QColor(233, 233, 233) : QColor(40, 40, 40);
    painter.setPen(ink);
    painter.drawText(notice, Qt::AlignHCenter | Qt::AlignVCenter | Qt::TextWordWrap, tr("No nodes here yet. Choose Add Node to get started."));
    painter.restore();
}
