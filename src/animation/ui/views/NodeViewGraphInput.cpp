// Eclipse - the Node View's graph: the mouse - press, drag, release, double click, right-click menu.
#include "animation/ui/views/NodeView.h"

#include <QAccessible>
#include <QCheckBox>
#include "animation/ui/panels/ColourEditor.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>

#include "model/document/Commands.h"
#include "animation/ui/panels/EffectsPanel.h"


void NodeView::pickGraphBody(int node, Qt::KeyboardModifiers modifiers)
{
    if (!(modifiers & (Qt::ControlModifier | Qt::ShiftModifier))) {
        m_portsPicked.clear();
        m_backdropPicked.clear();
    }
    if (!node)
        return;
    if (modifiers & Qt::ControlModifier)
        addPickedGraphNode(node);
    else if (!m_graphPicked.contains(node))
        pickGraphNode(node);
    else
        m_graphNode = node;
}
void NodeView::graphPress(QMouseEvent* event)
{
    m_pressPos = m_dragNow = event->position();
    m_moved = false;
    m_wireReverse = false;
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && m_spacePan)) {
        // A middle drag pans; or, as the preferences may say, moves the nodes picked.
        m_drag = event->button() == Qt::MiddleButton && !m_options.panMiddle && !m_graphPicked.isEmpty() ? DragGraphNode : DragPan;
        if (m_drag == DragGraphNode && !m_graphPicked.contains(m_graphNode))
            m_graphNode = m_graphPicked.last();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (graphPathRect().contains(m_pressPos)) {
        leaveGroup();
        return;
    }
    NodeGraph const& g = m_document->scene().graph;
    GraphPort const port = graphPortAt(m_pressPos);
    // Nearby pins share their hit halos at low zoom: start with the closest eligible pin.
    double const reach = port.node ? port.distance : std::max(kGraphPortFloor, kGraphPortRadius * m_zoom);
    if (TransformPort const transform = transformPortAt(m_pressPos, reach, true); transform.node) {
        m_drag = DragPeg;
        m_pegFrom = transform.out ? transform.node : transform.parent;
        m_pegChild = transform.out ? 0 : transform.node;
        update();
        return;
    }
    if (port.node) {
        m_portPress = {port.node, port.port, port.out};
        m_selectionPressModifiers = event->modifiers();
        if (connectionPointVisible(m_pressPos)
            && !connectionPointVisible(port.out ? graphOutPort(port.node, port.port) : graphInPort(port.node, port.port))) {
            // Keep the native press/release and plain card click, but don't start
            // a wire (or turn a rejected wire gesture into a node move).
            m_drag = DragWire;
            m_wireFrom = 0;
            m_unplugged = -1;
            return;
        }
    }
    if (port.node && port.out) {
        // Out of an output: a cable pulled to an input.
        m_drag = DragWire;
        m_wireFrom = port.node;
        m_wireFromPort = port.port;
        m_unplugged = -1;
        return;
    }
    if (port.node && !port.out) {
        // An input with a cable in it: preview a move, keeping the original until a compatible drop.
        for (int c = 0; c < g.cables.size(); ++c)
            if (g.cables[c].to == port.node && g.cables[c].toPort == port.port) {
                m_drag = DragWire;
                m_wireFrom = g.cables[c].from;
                m_wireFromPort = g.cables[c].fromPort;
                m_unplugged = c;
                update();
                return;
            }
        m_drag = DragWire;
        m_wireFrom = port.node;
        m_wireFromPort = port.port;
        m_unplugged = -1;
        m_wireReverse = true;
        update();
        return;
    }
    int const hit = graphNodeAt(m_pressPos);
    pickGraphBody(hit, event->modifiers());
    if (hit) {
        if (!(event->modifiers() & Qt::ControlModifier))
            m_drag = DragGraphNode;
        return;
    }
    if (int const c = graphCableAt(m_pressPos); c >= 0) {
        pickGraphCable(c);
        m_drag = DragDisconnect;
        return;
    }
    if (backdropPress(event))
        return;
    startBoxSelection(event);
    update();
}

void NodeView::graphMove(QMouseEvent* event)
{
    QPointF const now = event->position();
    if (m_drag == DragPan)
        m_pan += now - m_dragNow;
    else if (m_drag == DragGraphNode)
        m_moved = m_moved || (now - m_pressPos).manhattanLength() >= 4.0;
    if (m_drag == DragWire && !m_moved)
        m_moved = QLineF(m_pressPos, now).length() >= kWireClickDistance;
    if (m_drag == DragWire && now != m_dragNow && QAccessible::isActive()) {
        bool const replacing = connectionDrop(now).replaces;
        if (replacing && !m_replacementAnnounced) {
            QAccessibleAnnouncementEvent announcement(this, tr("Release to replace the existing wire."));
            QAccessible::updateAccessibility(&announcement);
        }
        m_replacementAnnounced = replacing;
    }
    m_dragNow = now;
    if (m_drag == DragBox)
        updateBoxSelection();
    if (m_drag != DragNone)
        update();
}

void NodeView::graphRelease(QMouseEvent* event)
{
    if (m_drag == DragWire || m_drag == DragPeg) {
        QPointF const at = event->position();
        if (m_drag == DragWire && QLineF(m_pressPos, at).length() < kWireClickDistance) {
            int body = 0;
            double const scaledReach = kGraphPortRadius * m_zoom;
            bool const clippedSource = !m_wireFrom;
            bool const cardClick = clippedSource ? connectionPointVisible(m_pressPos) && connectionPointVisible(at)
                                                 : scaledReach < kGraphPortFloor;
            if (!m_moved && cardClick && !connectionOverlayCovers(m_pressPos) && !connectionOverlayCovers(at)) {
                auto const& pin = m_portPress;
                QPointF const centre = pin.out ? graphOutPort(pin.node, pin.port) : graphInPort(pin.node, pin.port);
                // Let the added screen-space halo grab a wire, but not steal a click on the card.
                // Allow one logical pixel for rounding when a real pin is smaller than a pixel.
                if (clippedSource || QLineF(m_pressPos, centre).length() > std::max(1.0, scaledReach)) {
                    int const hit = graphNodeAt(m_pressPos);
                    QRectF const card = graphNodeRect(hit);
                    if (hit && card.contains(m_pressPos) && card.contains(at)
                        && (at == m_pressPos || graphNodeAt(at) == hit))
                        body = hit;
                }
            }
            clearConnectionDrag();
            if (body)
                pickGraphBody(body, m_selectionPressModifiers);
            else if (!clippedSource)
                pickPort(m_portPress, event->modifiers() & Qt::ControlModifier);
            update();
        } else {
            finishConnectionDrag(at);
        }
        return;
    }
    Drag const drag = m_drag;
    m_drag = DragNone;
    QPointF const at = event->position();
    if (drag == DragDisconnect && QLineF(m_pressPos, at).length() >= 4 && !connectionOverlayCovers(at)
        && !graphNodeAt(at) && graphCableAt(at) < 0) {
        deleteGraphSelection();
        return;
    }
    if (drag == DragBox) {
        m_dragNow = at;
        updateBoxSelection();
    }
    if (drag == DragGraphNode && m_moved) {
        NodeGraph g = m_document->scene().graph;
        QVector<int> moving = m_graphPicked;
        if (!moving.contains(m_graphNode))
            moving.push_back(m_graphNode);
        QPointF const delta = nodeDragDelta(at);
        for (int id : std::as_const(moving))
            if (int const i = g.nodeIndex(id); i >= 0)
                g.nodes[i].at += delta;
        m_document->setGraph(g, moving.size() > 1 ? tr("Move Nodes") : tr("Move Node"));
    }
    update();
}

void NodeView::graphDoubleClick(QMouseEvent* event)
{
    int const hit = graphNodeAt(event->position());
    GraphNode const* const n = m_document->scene().graph.node(hit);
    if (!n) {
        if (int const backdrop = backdropAt(event->position()); backdrop >= 0)
            editBackdrop(backdrop);
        return;
    }
    if (n->kind == GraphNode::Waypoint) {
        pickGraphNode(hit);
        onActionRenameWaypoint();
        return;
    }
    if (n->kind == GraphNode::Group) {
        drillIntoGroup(hit, true);
    } else if (n->kind == GraphNode::EffectNode) {
        editGraphNode(hit);
    } else if (n->kind == GraphNode::LayerNode) {
        if (int const l = m_document->scene().layerIndex(n->layer); l >= 0) {
            if (m_doubleClickEdits)
                emit editRequested(l);
            else
                emit renameRequested(l);
        }
    } else if (n->kind == GraphNode::Note) {
        bool ok = false;
        QString const text = QInputDialog::getMultiLineText(this, tr("Note"), tr("What it says:"), n->name, &ok);
        if (ok) {
            NodeGraph g = m_document->scene().graph;
            g.nodes[g.nodeIndex(hit)].name = text;
            m_document->setGraph(g, tr("Edit Note"));
        }
    } else if (n->kind == GraphNode::Composite) {
        editComposite(hit);
    } else if (n->kind == GraphNode::Display) {
        bool ok = false;
        QString const name = QInputDialog::getText(this, tr("Rename Node"), tr("Name:"), QLineEdit::Normal, graphNodeName(*n), &ok);
        if (ok) {
            NodeGraph g = m_document->scene().graph;
            g.nodes[g.nodeIndex(hit)].name = name;
            m_document->setGraph(g, tr("Rename Node"));
        }
    }
}

void NodeView::graphContextMenu(QPoint globalPos, QPointF widgetPos)
{
    Scene const& scene = m_document->scene();
    NodeGraph const& g = scene.graph;
    QPointF const graphPos = toGraph(widgetPos);
    int const hit = graphNodeAt(widgetPos);
    if (hit && !m_graphPicked.contains(hit))
        pickGraphNode(hit);
    if (!hit)
        if (int const c = graphCableAt(widgetPos); c >= 0)
            pickGraphCable(c);
    QMenu menu(this);
    QMenu* const add = menu.addMenu(tr("Add Node"));
    auto adder = [&](QString const& text, GraphNode::Kind kind) {
        connect(add->addAction(text), &QAction::triggered, this, [this, kind, graphPos] {
            GraphNode n;
            n.kind = kind;
            addGraphNode(n, graphPos);
        });
    };
    adder(tr("Composite"), GraphNode::Composite);
    adder(tr("Group"), GraphNode::Group);
    adder(tr("Note"), GraphNode::Note);
    connect(add->addAction(tr("Waypoint")), &QAction::triggered, this, [this, graphPos] { addWaypoint(graphPos, m_graphCable); });
    if (m_graphGroup == 0)
        adder(tr("Display"), GraphNode::Display);
    QMenu* const effects = add->addMenu(tr("Effect"));
    for (int t = 0; t < Effect::TypeCount; ++t) {
        if (t == Effect::Particles || t == Effect::MotionBlur)
            continue;   // (particles and motion blur work from a layer's drawings on other frames: they stay layer effects)
        Effect const e = Effect::made(Effect::Type(t));
        connect(effects->addAction(Effects::name(e, scene).section(QStringLiteral("  "), 0, 0)), &QAction::triggered, this, [this, e, graphPos] {
            GraphNode n;
            n.kind = GraphNode::EffectNode;
            n.effect = e;
            addGraphNode(n, graphPos);
        });
    }
    QMenu* const layerMenu = add->addMenu(tr("Layer"));
    for (Layer const& layer : scene.layers) {
        if (layer.kind == Layer::Peg || layer.kind == Layer::Camera || layer.kind == Layer::Sound || layer.kind == Layer::Group || layer.kind == Layer::Bone || layer.kind == Layer::Annotation)
            continue;
        if (g.layerNode(layer.id))
            continue;   // (a layer has one node)
        int const id = layer.id;
        QString label = layer.name;
        label.replace(u'&', QStringLiteral("&&"));
        connect(layerMenu->addAction(label), &QAction::triggered, this, [this, id, graphPos] {
            GraphNode n;
            n.kind = GraphNode::LayerNode;
            n.layer = id;
            addGraphNode(n, graphPos);
        });
    }
    layerMenu->setEnabled(!layerMenu->isEmpty());
    if (GraphNode const* const n = g.node(hit)) {
        menu.addSeparator();
        if (n->kind == GraphNode::Composite || n->kind == GraphNode::Group || (n->kind == GraphNode::EffectNode && n->effect.type == Effect::ImageSwitch)) {
            connect(menu.addAction(tr("Add Input Port")), &QAction::triggered, this, [this, hit] { changeGraphPorts(hit, false, 1); });
            connect(menu.addAction(tr("Remove Input Port")), &QAction::triggered, this, [this, hit] { changeGraphPorts(hit, false, -1); });
        }
        if (n->kind == GraphNode::Group) {
            connect(menu.addAction(tr("Add Output Port")), &QAction::triggered, this, [this, hit] { changeGraphPorts(hit, true, 1); });
            connect(menu.addAction(tr("Remove Output Port")), &QAction::triggered, this, [this, hit] { changeGraphPorts(hit, true, -1); });
            connect(menu.addAction(tr("Enter Group")), &QAction::triggered, this, [this, hit] { drillIntoGroup(hit, true); });
        }
        if (n->kind == GraphNode::EffectNode)
            connect(menu.addAction(tr("Edit Effect...")), &QAction::triggered, this, [this, hit] { editGraphNode(hit); });
        if (n->kind == GraphNode::Composite) {
            connect(menu.addAction(tr("Composite Settings...")), &QAction::triggered, this, [this, hit] { editComposite(hit); });
            if (m_graphPicked.size() > 1)
                connect(menu.addAction(tr("Connect to Composite")), &QAction::triggered, this, &NodeView::onActionConnectToComposite);
            // Pass Through: its inputs go on separately into the composite it feeds.
            QAction* const through = menu.addAction(tr("Pass Through"));
            through->setObjectName(QStringLiteral("NodePassThrough"));
            through->setCheckable(true);
            through->setChecked(n->passThrough);
            connect(through, &QAction::toggled, this, [this, hit](bool on) {
                NodeGraph g = m_document->scene().graph;
                if (int const i = g.nodeIndex(hit); i >= 0 && g.nodes[i].passThrough != on) {
                    g.nodes[i].passThrough = on;
                    m_document->setGraph(g, tr("Pass Through"));
                }
            });
        }
        if (n->kind == GraphNode::Waypoint)
            connect(menu.addAction(tr("Rename Waypoint")), &QAction::triggered, this, &NodeView::onActionRenameWaypoint);
        if (n->kind == GraphNode::LayerNode && !pictureless(*n)) {
            // Which of the layer's art layers the node gives (the Line Art, Colour Art, Underlay and Overlay nodes).
            QMenu* const arts = menu.addMenu(tr("Art Layers"));
            QString const names[4] = {tr("Underlay"), tr("Colour Art"), tr("Line Art"), tr("Overlay")};
            for (int sheet = Drawing::SheetCount - 1; sheet >= 0; --sheet) {
                QAction* const a = arts->addAction(names[sheet]);
                a->setCheckable(true);
                a->setChecked(n->sheets & (1 << sheet));
                connect(a, &QAction::toggled, this, [this, hit, sheet](bool on) {
                    NodeGraph g = m_document->scene().graph;
                    int const i = g.nodeIndex(hit);
                    if (i < 0)
                        return;
                    g.nodes[i].sheets = on ? (g.nodes[i].sheets | (1 << sheet)) : (g.nodes[i].sheets & ~(1 << sheet));
                    m_document->setGraph(g, tr("Art Layers of Node"));
                });
            }
        }
        if (n->kind != GraphNode::GroupIn && n->kind != GraphNode::GroupOut)
            connect(menu.addAction(tr("Delete Node")), &QAction::triggered, this, [this] { deleteGraphSelection(); });
    }
    if (!m_graphPicked.isEmpty()) {
        menu.addSeparator();
        QVector<int> const picked = m_graphPicked;
        connect(menu.addAction(tr("Group Selected Nodes")), &QAction::triggered, this, [this, picked] { groupGraphNodes(picked); });
        connect(menu.addAction(tr("Group Selection with Composite")), &QAction::triggered, this, [this, picked] { groupGraphNodesWithComposite(picked); });
    }
    menu.addSeparator();
    if (m_graphGroup)
        connect(menu.addAction(tr("Exit Group")), &QAction::triggered, this, &NodeView::leaveGroup);
    connect(menu.addAction(tr("Reset View")), &QAction::triggered, this, [this] { resetGraphView(); });
    addNavigationMenu(menu);
    connect(menu.addAction(tr("Stack the Layers Again")), &QAction::triggered, this, &NodeView::onActionStackLayers);
    menu.exec(globalPos);
}
