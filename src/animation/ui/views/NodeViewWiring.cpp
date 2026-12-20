// Eclipse - resolve picture and transform cable drops before changing the graph.
#include "animation/ui/views/NodeView.h"
#include "model/document/Commands.h"

#include <QLineF>
#include <algorithm>

void NodeView::clearConnectionDrag()
{
    if (m_drag == DragWire || m_drag == DragPeg)
        m_drag = DragNone;
    m_unplugged = -1;
    m_wireReverse = false;
    m_replacementAnnounced = false;
    m_pegFrom = m_pegChild = 0;
}

NodeView::ConnectionIssue NodeView::connectionError(GraphCable const& c, bool grow) const
{
    NodeGraph const& g = m_document->scene().graph;
    GraphNode const* a = g.node(c.from);
    GraphNode const* b = g.node(c.to);
    if (!a || !b || a->group != b->group || c.fromPort < 0 || c.fromPort >= a->outputs()
        || c.toPort < 0 || (grow ? c.toPort != b->inputs() : c.toPort >= b->inputs()))
        return {tr("Choose an input in the same group."), tr("Use the same group")};
    if (!b->accepts(c.toPort, a->portNames.value(c.fromPort))) {
        QString const name = b->portFilters.value(c.toPort);
        return {tr("That input takes only outputs named %1.").arg(name), tr("Needs %1").arg(name)};
    }
    if (g.feeds(c.to, c.from))
        return {tr("That connection would create a loop."), tr("Creates a loop")};
    return {};
}

bool NodeView::connectionPointVisible(QPointF at) const
{
    // Hit halos can extend beyond the picture painted in the parent viewport.
    return at.x() >= 0 && at.x() < width() && at.y() >= 0 && at.y() < height()
        && visibleRegion().contains(QPoint(int(at.x()), int(at.y())));
}

bool NodeView::connectionOverlayCovers(QPointF at) const
{
    return (m_navigation->isVisible() && QRectF(m_navigation->geometry()).contains(at))
        || visibleNavigatorRect().contains(at)
        || (graphMode() ? graphPathRect() : pathRect()).contains(at);
}

NodeView::ConnectionDrop NodeView::connectionDrop(QPointF at) const
{
    ConnectionDrop drop;
    drop.tip = at;
    if ((m_drag == DragWire && !m_wireFrom) || (!m_printing && connectionOverlayCovers(at)))
        return drop;

    auto reject = [&drop](QPointF anchor, ConnectionIssue issue) {
        drop.action = ConnectionDrop::Reject;
        drop.issue = std::move(issue);
        drop.hintAt = anchor;
        return drop;
    };
    auto layerTargetIssue = [] {
        return ConnectionIssue{tr("Choose a layer or its transform input."), tr("Use a layer")};
    };
    auto picturePin = [this](GraphPort const& pin) {
        return pin.out ? graphOutPort(pin.node, pin.port) : graphInPort(pin.node, pin.port);
    };

    // Snapped pin positions are in the live view's coordinate system only outside the lens or print rendering.
    // A halo reaching into the drawable view does not make its socket visible.
    // Outside pointer gestures, including letting go in space to detach, keep their existing meaning.
    bool const inside = !m_printing && !m_inLens && connectionPointVisible(at);
    auto const coveredPin = [this, inside](QPointF pin) {
        return !m_printing && !m_inLens && (connectionOverlayCovers(pin) || (inside && !connectionPointVisible(pin)));
    };
    Scene const& scene = m_document->scene();
    NodeGraph const& g = scene.graph;
    if (m_drag == DragPeg) {
        // A layer body or its transform input accepts a parent, never an image port or transform output.
        int const body = graphNodeAt(at);
        // Keep the screen-space grab margin outside cards; inside a small card it can swallow the entire drop target.
        double const reach = graphNodeRect(body).contains(at) ? 8.0 * m_zoom : std::max(6.0, 8.0 * m_zoom);
        GraphPort const picture = graphPortAt(at);
        bool const onPicturePin = picture.node && picture.distance <= reach;
        TransformPort const transform = transformPortAt(at, onPicturePin ? picture.distance : reach, false);
        if (transform.node && coveredPin(transform.out ? graphTransformOut(transform.node) : graphTransformIn(transform.node)))
            return drop;
        int const onto = transform.node ? transform.node : body;
        GraphNode const* from = g.node(m_pegFrom);
        GraphNode const* old = g.node(m_pegChild);
        drop.parent = from ? scene.layerIndex(from->layer) : -1;
        drop.oldChild = old ? scene.layerIndex(old->layer) : -1;
        if (transform.out || (!transform.node && onPicturePin))
            return reject(transform.out ? graphTransformOut(transform.node) : picturePin(picture), layerTargetIssue());
        GraphNode const* target = g.node(onto);
        if (!target) {
            // The established transform-input-to-empty gesture deliberately detaches the old child.
            if (drop.oldChild >= 0)
                drop.action = ConnectionDrop::Detach;
            return drop;
        }
        drop.child = target->kind == GraphNode::LayerNode ? scene.layerIndex(target->layer) : -1;
        if (drop.parent < 0 || drop.child < 0 || drop.parent == drop.child || scene.isAncestor(drop.child, drop.parent)) {
            QPointF const anchor = transform.node ? graphTransformIn(onto) : graphNodeRect(onto).center();
            return reject(anchor, drop.child < 0 ? layerTargetIssue()
                : ConnectionIssue{tr("That parent connection would create a loop."), tr("Creates a loop")});
        }
        drop.action = ConnectionDrop::Attach;
        drop.tip = graphTransformIn(onto);
        return drop;
    }

    GraphPort const pin = graphPortAt(at);
    QPointF const pinAt = pin.node ? picturePin(pin) : QPointF();
    if (pin.node && coveredPin(pinAt))
        return drop;
    if (pin.node && pin.out != m_wireReverse)
        return reject(pinAt, m_wireReverse
            ? ConnectionIssue{tr("Choose an output, not another input."), tr("Use an output")}
            : ConnectionIssue{tr("Choose an input, not another output."), tr("Use an input")});
    int to = pin.node, slot = pin.port;
    if (!to) {
        GraphNode const* body = g.node(graphNodeAt(at));
        if (!body)
            return drop;
        if (m_wireReverse || (body->kind != GraphNode::Composite && body->kind != GraphNode::Group && body->kind != GraphNode::GroupOut)) {
            return reject(graphNodeRect(body->id).center(), m_wireReverse
                ? ConnectionIssue{tr("Choose an output port."), tr("Use an output")}
                : ConnectionIssue{tr("Choose an input port."), tr("Use an input")});
        }
        to = body->id;
        // On a body, use the first free input; the cable being moved does not occupy its own slot.
        GraphCable const* old = m_unplugged >= 0 ? &g.cables.at(m_unplugged) : nullptr;
        for (slot = 0; slot < body->inputs(); ++slot) {
            GraphCable const* used = g.into(to, slot);
            if (!used || used == old)
                break;
        }
        drop.grow = slot == body->inputs();
    }
    drop.cable = m_wireReverse ? GraphCable{to, slot, m_wireFrom, m_wireFromPort} : GraphCable{m_wireFrom, m_wireFromPort, to, slot};
    QPointF const target = pin.node ? pinAt : drop.grow ? graphNodeRect(to).center() : graphInPort(to, slot);
    if (ConnectionIssue issue = connectionError(drop.cable, drop.grow); !issue.detail.isEmpty())
        return reject(target, std::move(issue));
    drop.action = ConnectionDrop::Connect;
    drop.tip = target;
    // Under the same threshold as graphRelease, this is still a port click.
    if (pin.node && !m_wireReverse && QLineF(m_pressPos, at).length() >= kWireClickDistance)
        if (GraphCable const* const previous = g.into(to, slot))
            drop.replaces = *previous != drop.cable;
    return drop;
}

void NodeView::commitPictureCable(GraphCable const& cable, bool grow, int oldIndex)
{
    NodeGraph const& original = m_document->scene().graph;
    GraphCable const* occupied = original.into(cable.to, cable.toPort);
    if ((oldIndex >= 0 && original.cables.at(oldIndex) == cable) || (oldIndex < 0 && occupied && *occupied == cable))
        return;   // Including its order: dropping a cable back is not an edit.
    NodeGraph g = original;
    if (grow) {
        GraphNode& target = g.nodes[g.nodeIndex(cable.to)];
        ++target.ports;
        int const mirror = target.kind == GraphNode::Group ? g.groupIn(target.id) : target.kind == GraphNode::GroupOut ? target.group : 0;
        if (int const index = g.nodeIndex(mirror); mirror && index >= 0)
            g.nodes[index].outPorts = target.ports;
    }
    if (oldIndex >= 0)
        g.cables.removeAt(oldIndex);
    auto target = std::find_if(g.cables.begin(), g.cables.end(), [&](GraphCable const& c) { return c.to == cable.to && c.toPort == cable.toPort; });
    if (target == g.cables.end())
        g.cables.push_back(cable);
    else
        *target = cable;
    m_document->setGraph(g, oldIndex >= 0 ? tr("Move Cable") : tr("Connect"));
}

bool NodeView::connectGraph(int from, int fromPort, int to, int toPort)
{
    GraphCable const cable{from, fromPort, to, toPort};
    if (QString const why = connectionError(cable, false).detail; !why.isEmpty()) {
        emit statusMessage(why);
        return false;
    }
    commitPictureCable(cable, false, -1);
    return true;
}

void NodeView::finishConnectionDrag(QPointF at)
{
    ConnectionDrop const drop = connectionDrop(at);
    int const oldIndex = m_unplugged;
    clearConnectionDrag();
    if (drop.action == ConnectionDrop::Connect) {
        commitPictureCable(drop.cable, drop.grow, oldIndex);
    } else if (drop.action == ConnectionDrop::Attach) {
        bool const moveOld = drop.oldChild >= 0 && drop.oldChild != drop.child;
        bool const attach = m_document->scene().parentIndex(drop.child) != drop.parent;
        if (attach && moveOld) {
            m_document->beginMacro(tr("Move Parent Connection"));
            if (m_document->setParent(drop.child, drop.parent))
                m_document->setParent(drop.oldChild, -1);
            m_document->endMacro();
        } else if (attach) {
            m_document->setParent(drop.child, drop.parent);
        } else if (moveOld) {
            m_document->setParent(drop.oldChild, -1);
        }
    } else if (drop.action == ConnectionDrop::Detach) {
        m_document->setParent(drop.oldChild, -1);
    } else if (!drop.issue.detail.isEmpty()) {
        emit statusMessage(drop.issue.detail);
    } else if (oldIndex >= 0) {
        emit statusMessage(tr("No input chosen. The original cable is unchanged."));
    }
    update();
}
