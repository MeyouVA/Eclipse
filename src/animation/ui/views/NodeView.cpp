// Eclipse - the Node View: made, groups entered and left, where nodes and cables lie, the navigator, zoom.
#include "animation/ui/views/NodeView.h"
#include "actions/theme/InterfaceColours.h"

#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <cmath>

#include "model/document/Commands.h"
#include "render/effects/Effects.h"

NodeView::NodeView(Document* document, QWidget* parent) : QWidget(parent), m_document(document)
{
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(false);
    setAcceptDrops(true);       // from the Node Library
    auto const forgetParent = [this] { m_parentViewport.reset(); };
    connect(m_document, &Document::resetDone, this, forgetParent);
    connect(m_document, &Document::levelChanged, this, forgetParent);
    connect(m_document, &Document::resetDone, this, &NodeView::loadBookmarks);
    connect(m_document, &Document::levelChanged, this, [this] { ++m_bookmarkSession; });
    connect(m_document, &Document::changed, this, [this] {
        retireMissingBookmarks();
        dismissNodeTooltip();
        m_thumbCache.clear();
        m_backdropPicked.removeIf([this](int index) { return index < 0 || index >= backdrops().size(); });
        m_portsPicked.removeIf([this](PortRef const& port) { return !m_document->scene().graph.node(port.node); });
        m_backdropDrag = -1;
        m_thumbDrag = 0;
        m_drag = DragNone;
        m_dragLayer = -1;
        clearConnectionDrag();
        m_cable = -1;
        // (The graph changed: a cable picked by its place may be another now; a group gone into may be gone.)
        m_graphCable = -1;
        NodeGraph const& g = m_document->scene().graph;
        if (m_graphGroup && !g.node(m_graphGroup))
            m_graphGroup = 0;
        if (m_graphNode && !g.node(m_graphNode))
            m_graphNode = 0;
        m_graphPicked.removeIf([&](int id) { auto const* node = g.node(id); return !node || node->group != m_graphGroup; });
        m_layerPicked.removeIf([&](int id) { return m_document->scene().layerIndex(id) < 0; });
        if (m_parentViewport && !parentViewportMatches(*m_parentViewport))
            m_parentViewport.reset();
        updateGroupPicker();
        update();
    });
    createNavigation();
    loadBookmarks();
}

int NodeView::find(QString const& text)
{
    bool const wired = graphMode();
    auto const matches = findMatches(text);
    int const found = revealNextMatch(matches);
    if (found < 0)
        return -1;
    return wired ? matches[found].key : matches[found].row;
}

QVector<NodeView::FindMatch> NodeView::findMatches(QString const& text) const
{
    QVector<FindMatch> matches;
    QString const wanted = text.trimmed();
    if (wanted.isEmpty())
        return matches;
    Scene const& scene = m_document->scene();
    if (graphMode()) {
        for (int row = 0; row < scene.graph.nodes.size(); ++row) {
            GraphNode const& node = scene.graph.nodes[row];
            QString const name = graphNodeName(node);
            if (name.contains(wanted, Qt::CaseInsensitive))
                matches.push_back({row, node.id, name});
        }
    } else {
        for (int row = 0; row < scene.layers.size(); ++row) {
            Layer const& layer = scene.layers[row];
            if (layer.name.contains(wanted, Qt::CaseInsensitive))
                matches.push_back({row, layer.id, layer.name});
        }
    }
    return matches;
}

int NodeView::revealNextMatch(QVector<FindMatch> const& matches)
{
    if (matches.isEmpty())
        return -1;
    Scene const& scene = m_document->scene();
    bool const wired = graphMode();
    int const current = wired ? scene.graph.nodeIndex(m_graphNode) : (m_layer < 0 ? -1 : m_layer % int(scene.layers.size()));
    // Search still starts after the current node and wraps in document order across groups.
    auto const next = std::upper_bound(matches.cbegin(), matches.cend(), current,
                                      [](int row, FindMatch const& match) { return row < match.row; });
    int const found = next == matches.cend() ? 0 : int(next - matches.cbegin());
    FindMatch const& match = matches[found];
    if (wired) {
        int const group = scene.graph.nodes[match.row].group;
        if (group != m_graphGroup)
            enterGraphGroup(group);
        pickGraphNode(match.key);
        frameSearchResult(graphNodeRect(match.key));
    } else {
        int const layer = match.row;
        m_layer = layer;
        int group = -1;
        for (int up = scene.parentIndex(layer), guard = 0; up >= 0 && guard < 256 && group < 0; up = scene.parentIndex(up))
            if (scene.layers[up].kind == Layer::Group)
                group = up;
        int const level = group < 0 ? 0 : scene.layers[group].id;
        if (level != m_groupId)
            m_parentViewport.reset();
        m_groupId = level;
        updateGroupPicker();
        m_layerPicked = {match.key};
        frameSearchResult(nodeRect(layer));
        emit layerPicked(layer);
    }
    return found;
}

static char const* const kNodeMime = "application/x-eclipse-node";

void NodeView::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat(QLatin1String(kNodeMime)))
        event->acceptProposedAction();
}

void NodeView::dragMoveEvent(QDragMoveEvent* event)
{
    if (event->mimeData()->hasFormat(QLatin1String(kNodeMime)))
        event->acceptProposedAction();
}

void NodeView::dropEvent(QDropEvent* event)
{
    if (!event->mimeData()->hasFormat(QLatin1String(kNodeMime)))
        return;
    event->acceptProposedAction();
    // (Its node with its middle under the pointer.)
    emit nodeDropped(QString::fromUtf8(event->mimeData()->data(QLatin1String(kNodeMime))),
                     toGraph(event->position()) - QPointF(kNodeWidth / 2.0, kNodeHeight / 2.0));
}

void NodeView::setCurrentCell(int layer, int frame)
{
    m_frame = frame;
    if (layer != m_layer) {
        m_layer = layer;
        // A layer chosen elsewhere that is not on show: the view goes to the level it is on.
        Scene const& scene = m_document->scene();
        if (layer >= 0 && layer < scene.layers.size() && !m_layerPicked.contains(scene.layers[layer].id))
            m_layerPicked = {scene.layers[layer].id};
        if (!graphMode() && layer >= 0 && layer < scene.layers.size() && layer != enteredGroup() && !nodeShown(layer)) {
            m_parentViewport.reset();
            int group = -1;
            for (int up = scene.parentIndex(layer), guard = 0; up >= 0 && guard < 256 && group < 0; up = scene.parentIndex(up), ++guard)
                if (scene.layers[up].kind == Layer::Group)
                    group = up;
            m_groupId = group >= 0 ? scene.layers[group].id : 0;
            updateGroupPicker();
            m_centred = false;
        }
        update();
    }
}

int NodeView::enteredGroup() const
{
    Scene const& scene = m_document->scene();
    int const at = m_groupId != 0 ? scene.layerIndex(m_groupId) : -1;
    return at >= 0 && scene.layers[at].kind == Layer::Group ? at : -1;
}

bool NodeView::nodeShown(int layer) const
{
    Scene const& scene = m_document->scene();
    if (layer < 0 || layer >= scene.layers.size())
        return false;
    // The nearest group it is in is the one the view is inside (or it is in none, and the view is at the top).
    int group = -1;
    for (int up = scene.parentIndex(layer), guard = 0; up >= 0 && guard < 256 && group < 0; up = scene.parentIndex(up), ++guard)
        if (scene.layers[up].kind == Layer::Group)
            group = up;
    return group == enteredGroup();
}

void NodeView::enterGroup(int layer)
{
    enterGroup(layer, false);
}

void NodeView::enterGroup(int layer, bool rememberParent)
{
    Scene const& scene = m_document->scene();
    if (layer < 0 || layer >= scene.layers.size() || scene.layers[layer].kind != Layer::Group)
        return;
    int const id = scene.layers[layer].id;
    if (rememberParent)
        drillIntoGroup(id, false);
    else
        showLayerGroup(id);
}

void NodeView::showLayerGroup(int id)
{
    showGroup(id, false);
}

void NodeView::leaveGroup()
{
    auto const& scene = m_document->scene();
    bool const wired = graphMode();
    int parent = 0;
    if (wired) {
        if (auto const* node = scene.graph.node(m_graphGroup))
            parent = node->group;
    } else {
        int const inside = enteredGroup();
        if (inside < 0) {
            m_groupId = 0;
            m_parentViewport.reset();
            return;
        }
        for (int up = scene.parentIndex(inside), guard = 0; up >= 0 && guard < 256; up = scene.parentIndex(up), ++guard)
            if (scene.layers[up].kind == Layer::Group) {
                parent = scene.layers[up].id;
                break;
            }
    }
    auto saved = std::move(m_parentViewport);
    if (saved && (!parentViewportMatches(*saved) || saved->childPath[saved->childPath.size() - 2] != parent))
        saved.reset();
    showGroup(parent, wired, saved ? &*saved : nullptr);
}

void NodeView::onActionEnterGroup()
{
    if (graphMode()) {
        GraphNode const* const node = m_document->scene().graph.node(m_graphNode);
        if (node && node->kind == GraphNode::Group)
            drillIntoGroup(node->id, true);
    } else {
        enterGroup(m_layer, true);
    }
}

QString NodeView::pathText() const
{
    return groupPathText(groupTrail(false), false);
}

QVector<int> NodeView::groupInputs() const
{
    Scene const& scene = m_document->scene();
    int const inside = enteredGroup();
    QVector<int> out;
    for (int l = 0; inside >= 0 && l < scene.layers.size(); ++l)
        if (scene.parentIndex(l) == inside && nodeShown(l))
            out.push_back(l);
    return out;
}

QRectF NodeView::groupInputRect() const
{
    if (enteredGroup() < 0)
        return QRectF();
    QVector<QPointF> const p = positions();
    double top = 0.0;
    bool any = false;
    for (int l = 0; l < p.size(); ++l)
        if (nodeShown(l)) {
            top = any ? std::min(top, p[l].y()) : p[l].y();
            any = true;
        }
    return QRectF(toWidget(QPointF(compositePos(p).x(), top - 84.0)), QSizeF(kNodeWidth * m_zoom, kNodeHeight * m_zoom));
}

QRectF NodeView::groupOutputRect() const
{
    if (enteredGroup() < 0)
        return QRectF();
    QRectF const composite(toWidget(compositePos(positions())), QSizeF(kNodeWidth * m_zoom, kNodeHeight * m_zoom));
    return QRectF(composite.left(), composite.bottom() + 40.0 * m_zoom, composite.width(), composite.height());
}

QRectF NodeView::pathRect() const
{
    QString const text = pathText();
    return text.isEmpty() ? QRectF() : QRectF(6.0, 6.0, fontMetrics().horizontalAdvance(text) + 34.0, 22.0);
}

QVector<QPointF> NodeView::positions() const
{
    Scene const& scene = m_document->scene();
    int const n = int(scene.layers.size());
    QVector<QPointF> out(n);
    QVector<bool> done(n, false);
    QVector<QVector<int>> children(n);
    for (int l = 0; l < n; ++l) {
        int const parent = scene.parentIndex(l);
        if (parent >= 0)
            children[parent].push_back(l);
    }
    int slot = 0;
    auto place = [&](auto&& self, int l, int guard) -> void {
        if (done[l] || guard > 256)
            return;
        done[l] = true;
        if (children[l].isEmpty()) {
            out[l] = QPointF(slot++ * (kNodeWidth + 36.0), 0.0);
            return;
        }
        double left = 1e300, right = -1e300, top = 1e300;
        for (int c : children[l]) {
            self(self, c, guard + 1);
            left = std::min(left, out[c].x());
            right = std::max(right, out[c].x());
            top = std::min(top, out[c].y());
        }
        out[l] = QPointF((left + right) / 2.0, top - 84.0);
    };
    for (int l = n - 1; l >= 0; --l)
        if (scene.parentIndex(l) < 0)
            place(place, l, 0);
    for (int l = n - 1; l >= 0; --l)
        place(place, l, 0);  // anything a damaged file left in a loop
    for (int l = 0; l < n; ++l)
        if (scene.layers[l].nodePlaced)
            out[l] = scene.layers[l].nodePos;
    return out;
}

QPointF NodeView::compositePos(QVector<QPointF> const& positions) const
{
    Scene const& scene = m_document->scene();
    double sum = 0.0, lowest = 0.0;
    int count = 0;
    for (int l = 0; l < scene.layers.size(); ++l) {
        if (!scene.layers[l].holdsDrawings())
            continue;
        sum += positions[l].x();
        // Room for the effects that hang under a drawing.
        double const bottom = positions[l].y() + 40.0 * scene.layers[l].effects.size();
        lowest = count == 0 ? bottom : std::max(lowest, bottom);
        ++count;
    }
    return count ? QPointF(sum / count, lowest + 96.0) : QPointF(0.0, 96.0);
}

QRectF NodeView::nodeRect(int layer) const
{
    QVector<QPointF> const p = positions();
    if (layer < 0 || layer >= p.size())
        return QRectF();
    return QRectF(toWidget(p[layer]), QSizeF(kNodeWidth * m_zoom, kNodeHeight * m_zoom));
}

QPointF NodeView::outPort(int layer) const
{
    QRectF const r = nodeRect(layer);
    return QPointF(r.center().x(), r.bottom());
}

void NodeView::setNavigatorShown(bool on)
{
    if (m_navigator != on)
        dismissNodeTooltip();
    m_navigator = on;
    update();
}

void NodeView::setStraightCables(bool on)
{
    setCableType(on ? 1 : (m_options.cableType == 1 ? 0 : m_options.cableType));
}

void NodeView::setCableType(int type)
{
    m_options.cableType = std::clamp(type, 0, 2);
    update();
}

void NodeView::setOptions(Options const& options)
{
    m_options = options;
    m_options.cableType = std::clamp(m_options.cableType, 0, 2);
    m_thumbCache.clear();
    update();
}

QVector<QPointF> NodeView::cablePoints(QPointF from, QPointF to) const
{
    if (m_options.cableType == 1) {
        QVector<QPointF> out;
        for (int i = 0; i <= 24; ++i)
            out.push_back(from + (to - from) * (i / 24.0));
        return out;
    }
    if (m_options.cableType == 2) {
        // Straight runs with square corners: down out of the port, across, down into the other (eight points along each run).
        double const middle = (from.y() + to.y()) / 2.0;
        QPointF const corners[4] = {from, QPointF(from.x(), middle), QPointF(to.x(), middle), to};
        QVector<QPointF> out;
        for (int run = 0; run < 3; ++run)
            for (int i = run == 0 ? 0 : 1; i <= 8; ++i)
                out.push_back(corners[run] + (corners[run + 1] - corners[run]) * (i / 8.0));
        return out;
    }
    // An S: down out of the port, across, down into the other.
    double const reach = std::max(24.0, std::abs(to.y() - from.y()) / 2.0);
    QPainterPath path(from);
    path.cubicTo(from + QPointF(0, reach), to - QPointF(0, reach), to);
    QVector<QPointF> out;
    for (int i = 0; i <= 24; ++i)
        out.push_back(path.pointAtPercent(i / 24.0));
    return out;
}

bool NodeView::cableContains(QVector<QPointF> const& points, QPointF position, double reach)
{
    for (qsizetype i = 1; i < points.size(); ++i) {
        QPointF const from = points[i - 1], delta = points[i] - from;
        double const lengthSquared = QPointF::dotProduct(delta, delta);
        double const t = lengthSquared > 0.0 ? std::clamp(QPointF::dotProduct(position - from, delta) / lengthSquared, 0.0, 1.0) : 0.0;
        if (QLineF(from + delta * t, position).length() <= reach)
            return true;
    }
    return false;
}

QPointF NodeView::cableMiddle(int child) const
{
    int const parent = m_document->scene().parentIndex(child);
    if (parent < 0)
        return QPointF();
    QRectF const r = nodeRect(child);
    return cablePoints(outPort(parent), QPointF(r.center().x(), r.top()))[12];
}

int NodeView::nodeAt(QPointF widgetPos) const
{
    QVector<QPointF> const p = positions();
    Scene const& scene = m_document->scene();
    for (int l = int(p.size()) - 1; l >= 0; --l) {
        if (!nodeShown(l))
            continue;
        if (QRectF(toWidget(p[l]), QSizeF(kNodeWidth * m_zoom, kNodeHeight * m_zoom)).contains(widgetPos))
            return l;
        // The effects that hang under a layer (particles, blurs ...) are its own: a press on one is a press on the layer.
        for (int e = 0; l < scene.layers.size() && e < scene.layers[l].effects.size(); ++e)
            if (QRectF(toWidget(p[l] + QPointF(0, 40.0 * (e + 1))), QSizeF(kNodeWidth * m_zoom, kNodeHeight * m_zoom)).contains(widgetPos))
                return l;
    }
    return -1;
}

QRectF NodeView::layerCompositeRect() const
{
    return QRectF(toWidget(compositePos(positions())), QSizeF(kNodeWidth * m_zoom, kNodeHeight * m_zoom));
}

QRectF NodeView::layerDisplayRect() const
{
    QRectF const composite = layerCompositeRect();
    return QRectF(composite.left(), composite.bottom() + 40.0 * m_zoom, composite.width(), composite.height());
}

void NodeView::wireKeepingLayout()
{
    if (graphMode())
        return;
    Scene const& scene = m_document->scene();
    QVector<QPointF> const pos = positions();
    QPointF const composite = compositePos(pos);
    NodeGraph g = scene.graphFromLayers();
    for (GraphNode& n : g.nodes) {
        if (n.group != 0)
            continue;
        if (n.kind == GraphNode::LayerNode) {
            if (int const l = scene.layerIndex(n.layer); l >= 0 && l < pos.size() && nodeShown(l))
                n.at = pos[l];
        } else if (n.kind == GraphNode::Composite) {
            n.at = composite;
        } else if (n.kind == GraphNode::Display) {
            n.at = composite + QPointF(0.0, kNodeHeight + 40.0);
        }
    }
    m_graphGroup = 0;
    m_graphPicked.clear();
    m_graphNode = 0;
    m_document->setGraph(g, tr("Wire the Graph by Hand"));
    emit statusMessage(tr("The graph is now wired by hand: every node can be picked, moved and cabled. Node View > Stack the Layers Again goes back."));
    update();
}

int NodeView::cableAt(QPointF widgetPos) const
{
    Scene const& scene = m_document->scene();
    for (int l = 0; l < scene.layers.size(); ++l) {
        int const parent = scene.parentIndex(l);
        if (parent < 0 || !nodeShown(l) || !nodeShown(parent))
            continue;
        QRectF const r = nodeRect(l);
        if (cableContains(cablePoints(outPort(parent), QPointF(r.center().x(), r.top())), widgetPos, 6.0))
            return l;
    }
    return -1;
}

QRectF NodeView::graphBounds() const
{
    QVector<QPointF> const p = positions();
    QRectF all(compositePos(p), QSizeF(kNodeWidth, kNodeHeight + 70.0));
    for (int l = 0; l < p.size(); ++l)
        if (nodeShown(l))
            all = all.united(QRectF(p[l], QSizeF(kNodeWidth, kNodeHeight)));
    if (enteredGroup() >= 0)
        all = all.united(QRectF(QPointF(compositePos(p).x(), all.top() - 84.0), QSizeF(kNodeWidth, kNodeHeight)));
    return all;
}

QRectF NodeView::navigatorRect() const
{
    int const graphHeight = height() - m_navigation->height();
    bool const room = hasNavigatorRoom();
    // A compact map leaves room for the graph and stays above the navigation controls.
    bool const compact = room && (width() <= 320 || height() <= 200);
    double const wide = compact ? std::min(130.0, width() - 36.0) : 130.0;
    double const tall = compact ? std::clamp(graphHeight / 4.0, 24.0, 56.0) : 84.0;
    bool const left = m_navigatorCorner == 0 || m_navigatorCorner == 3;
    QRectF map(left ? 6.0 : width() - wide - 6.0, m_navigatorCorner >= 2 ? std::max(6.0, graphHeight - tall - 8.0) : 6.0, wide, tall);
    if (room) {
        QRectF const path = graphMode() ? graphPathRect() : pathRect();
        if (map.intersects(path))
            map.moveTop(path.bottom() + 6.0);
    }
    return map;
}

bool NodeView::hasNavigatorRoom() const
{
    return width() >= 156 && height() - m_navigation->height() >= 92;
}

QRectF NodeView::visibleNavigatorRect() const
{
    if (!m_navigator || !hasNavigatorRoom())
        return {};
    QRectF const map = navigatorRect();
    return map.bottom() <= height() - m_navigation->height() - 8.0 ? map : QRectF();
}

bool NodeView::panFromNavigator(QPointF const& at)
{
    QRectF const map = visibleNavigatorRect();
    if (!map.contains(at))
        return false;
    QRectF const inner = map.adjusted(5, 5, -5, -5);
    QRectF const all = graphMode() ? graphLevelBounds().adjusted(-20, -20, 20, 20) : graphBounds();
    double const scale = std::min(inner.width() / std::max(all.width(), 1.0), inner.height() / std::max(all.height(), 1.0));
    QPointF const graph = all.center() + (at - inner.center()) / scale;
    QPointF const centre(width() / 2.0, height() / 2.0);
    // Keep the clicked graph point exact, but don't land it behind the navigator itself.
    QPointF const landing = map.contains(centre) ? graphPlacement(QSizeF(kNodeWidth, kNodeHeight), m_zoom, false).centre
                                                 : centre;
    m_pan = landing - graph * m_zoom;
    m_drag = DragNavigator;
    update();
    return true;
}

QPointF NodeView::navigatorPoint(QPointF graph) const
{
    // The whole graph fitted into the map, with a little room round it.
    QRectF const map = navigatorRect().adjusted(5, 5, -5, -5), all = graphBounds();
    double const k = std::min(map.width() / std::max(all.width(), 1.0), map.height() / std::max(all.height(), 1.0));
    return map.center() + (graph - all.center()) * k;
}

void NodeView::onActionResetPan()
{
    m_pan = QPointF(width() / 2.0, height() / 2.0) - (graphMode() ? graphLevelBounds() : graphBounds()).center() * m_zoom;
    m_centred = true;
    update();
}
