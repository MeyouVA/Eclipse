#include "model/scene/NodeImageTrace.h"

#include <QHash>
#include <QSet>

namespace NodeImageTrace {
namespace {
constexpr qsizetype maxCables = 16384;
constexpr int maxSockets = 32768, maxPorts = 256, maxAncestors = 64, maxRows = 512;

struct Sockets {
    int input, output;
};

struct Edge {
    int from, to;
    Link link;
};

enum Allow { Picture = 0, Matte = 1, Uninspected = 2 };

bool follows(Link link, int policy)
{
    return link == Link::Matte ? (policy & Matte) != 0 : link == Link::Uninspected ? (policy & Uninspected) != 0 : true;
}

class Wiring {
public:
    explicit Wiring(NodeGraph const& graph) : m_graph(graph) {}

    Status setup()
    {
        if (m_graph.nodes.size() > maxNodes || m_graph.cables.size() > maxCables)
            return Status::TooLarge;
        for (GraphNode const& node : m_graph.nodes) {
            if (node.id <= 0 || m_nodes.contains(node.id) || unsigned(node.kind) >= unsigned(GraphNode::KindCount)
                || (node.kind == GraphNode::EffectNode && unsigned(node.effect.type) >= unsigned(Effect::TypeCount)))
                return Status::Invalid;
            int const inputs = node.inputs(), outputs = node.outputs();
            if (inputs > maxPorts || outputs > maxPorts || m_ports.size() + inputs + outputs > maxSockets)
                return Status::TooLarge;
            m_nodes.insert(node.id, &node);
            int const start = int(m_ports.size());
            m_sockets.insert(node.id, {start, start + inputs});
            for (int p = 0; p < inputs; ++p)
                m_ports.append({node.id, p, false});
            for (int p = 0; p < outputs; ++p)
                m_ports.append({node.id, p, true});
        }
        m_forward.resize(m_ports.size());
        m_backward.resize(m_ports.size());
        for (GraphNode const& node : m_graph.nodes) {
            int guard = 0;
            for (int id = node.group; id;) {
                GraphNode const* const owner = m_nodes.value(id);
                if (!owner || owner->kind != GraphNode::Group || ++guard > maxAncestors)
                    return Status::Invalid;
                id = owner->group;
            }
            if (node.kind != GraphNode::GroupIn && node.kind != GraphNode::GroupOut)
                continue;
            auto& bridges = node.kind == GraphNode::GroupIn ? m_groupIn : m_groupOut;
            if (!node.group || bridges.contains(node.group))
                return Status::Invalid;
            bridges.insert(node.group, &node);
        }
        QSet<int> inputsTaken;
        for (GraphCable const& cable : m_graph.cables) {
            GraphNode const* const from = m_nodes.value(cable.from);
            GraphNode const* const to = m_nodes.value(cable.to);
            if (!from || !to || from->group != to->group || cable.fromPort < 0 || cable.fromPort >= from->outputs()
                || cable.toPort < 0 || cable.toPort >= to->inputs())
                return Status::Invalid;
            int const target = input(to->id, cable.toPort);
            if (inputsTaken.contains(target))
                return Status::Invalid;
            inputsTaken.insert(target);
            add(output(from->id, cable.fromPort), target, Link::Cable);
        }
        for (GraphNode const& node : m_graph.nodes)
            addRelay(node);
        return Status::ImageRoute;
    }

    Result inspect(int drawing, int display) const
    {
        GraphNode const* const source = m_nodes.value(drawing);
        GraphNode const* const target = m_nodes.value(display);
        if (!source || source->kind != GraphNode::LayerNode || source->symbolLayer || source->layer <= 0
            || !target || target->kind != GraphNode::Display || target->group)
            return {};
        int const start = output(drawing, 0), finish = input(display, 0);
        auto const forward = visit(start, false, Picture);
        if (forward[finish]) {
            auto result = describe(Status::ImageRoute, start, finish, Picture, forward);
            auto const uncertain = visit(start, false, Uninspected);
            auto const upstream = visit(finish, true, Uninspected);
            for (auto const& edge : m_edges)
                if (edge.link == Link::Uninspected && uncertain[edge.from] && upstream[edge.to]) {
                    result.moreUninspected = true;
                    break;
                }
            return result;
        }
        if (visit(start, false, Uninspected)[finish])
            return {Status::Unsupported};
        auto const matte = visit(start, false, Matte);
        if (matte[finish])
            return describe(Status::MatteOnly, start, finish, Matte, matte);
        if (visit(start, false, Matte | Uninspected)[finish])
            return {Status::Unsupported};
        return {Status::NoRoute};
    }

private:
    int input(int node, int port) const { return m_sockets.value(node).input + port; }
    int output(int node, int port) const { return m_sockets.value(node).output + port; }

    void add(int from, int to, Link label)
    {
        int const index = int(m_edges.size());
        m_edges.append({from, to, label});
        m_forward[from].append(index);
        m_backward[to].append(index);
    }

    void addRelay(GraphNode const& node)
    {
        int const id = node.id;
        auto relay = [&](int in, int out, Link label = Link::Relay) {
            add(input(id, in), output(id, out), label);
        };
        switch (node.kind) {
        case GraphNode::Waypoint:
            relay(0, 0);
            break;
        case GraphNode::Composite:
            // A disabled composite or group uses its first input, just as paintGraph does.
            for (int in = 0; in < node.inputs() && (node.enabled || !in); ++in)
                relay(in, 0, node.enabled ? Link::Relay : Link::Bypass);
            break;
        case GraphNode::Group:
            if (!node.enabled) {
                for (int out = 0; out < node.outputs() && node.inputs(); ++out)
                    relay(0, out, Link::Bypass);
            } else if (auto const* mirror = m_groupOut.value(id)) {
                for (int out = 0; out < node.outputs() && out < mirror->inputs(); ++out)
                    add(input(mirror->id, out), output(id, out), Link::OutOfGroup);
            }
            break;
        case GraphNode::GroupIn: {
            auto const* owner = m_nodes.value(node.group);
            for (int out = 0; owner && out < node.outputs() && out < owner->inputs(); ++out)
                add(input(owner->id, out), output(id, out), Link::IntoGroup);
            break;
        }
        case GraphNode::EffectNode: {
            using E = Effect;
            auto const type = node.effect.type;
            if (!node.effect.enabled) {
                relay(0, 0, Link::Bypass);
            } else if (type == E::Cutter || type == E::Tone || type == E::Highlight || type == E::MatteBlur
                       || type == E::VariableBlur || type == E::DifferenceKeyer) {
                relay(0, 0);
                relay(1, 0, Link::Matte);
            } else if (node.inputs() != 1 || type == E::ImageSwitch || type == E::Script || type == E::External) {
                // Do not guess the image inputs of a switch, multi-image operation, or executable effect.
                for (int in = 0; in < node.inputs(); ++in)
                    relay(in, 0, Link::Uninspected);
            } else {
                relay(0, 0);
            }
            break;
        }
        default:
            break;
        }
    }


    QVector<char> visit(int start, bool reverse, int policy) const
    {
        auto const& adjacent = reverse ? m_backward : m_forward;
        QVector<char> reached(m_ports.size(), 0);
        QVector<int> pending{start};
        reached[start] = 1;
        for (qsizetype at = 0; at < pending.size(); ++at) {
            for (int i : adjacent[pending[at]]) {
                auto const& edge = m_edges[i];
                int const next = reverse ? edge.from : edge.to;
                if (!reached[next] && follows(edge.link, policy)) {
                    reached[next] = 1;
                    pending.append(next);
                }
            }
        }
        return reached;
    }

    Result describe(Status status, int start, int finish, int policy, QVector<char> const& forward) const
    {
        // Visit each socket and relevant edge once, in dependency order from the Display.
        Result result;
        result.status = status;
        QVector<char> relevant(m_edges.size(), 0), seen(m_ports.size(), 0);
        QVector<int> incoming(m_ports.size(), 0), reverse{finish};
        seen[finish] = 1;
        for (qsizetype at = 0; at < reverse.size(); ++at) {
            for (int i : m_backward[reverse[at]]) {
                auto const& edge = m_edges[i];
                if (!forward[edge.from] || !follows(edge.link, policy))
                    continue;
                relevant[i] = 1;
                ++incoming[edge.to];
                if (edge.link == Link::Cable)
                    ++result.wires;
                if (edge.link != Link::Relay) {
                    if (result.totalSteps++ < maxRows)
                        result.steps.append({m_ports[edge.from], m_ports[edge.to], edge.link});
                }
                if (!seen[edge.from]) {
                    seen[edge.from] = 1;
                    reverse.append(edge.from);
                }
            }
        }
        QVector<int> ordered;
        if (!seen[start])
            return {};
        for (int socket : reverse)
            if (!incoming[socket])
                ordered.append(socket);
        for (qsizetype at = 0; at < ordered.size(); ++at)
            for (int i : m_forward[ordered[at]])
                if (relevant[i] && !--incoming[m_edges[i].to])
                    ordered.append(m_edges[i].to);
        // A relevant cycle in damaged data is not a supported picture route.
        return ordered.size() == reverse.size() ? result : Result{Status::Unsupported};
    }

    NodeGraph const& m_graph;
    QHash<int, GraphNode const*> m_nodes, m_groupIn, m_groupOut;
    QHash<int, Sockets> m_sockets;
    QVector<Port> m_ports;
    QVector<Edge> m_edges;
    QVector<QVector<int>> m_forward, m_backward;
};
}

Result inspect(NodeGraph const& graph, int drawing, int display)
{
    Wiring wiring(graph);
    Status const ready = wiring.setup();
    return ready == Status::ImageRoute ? wiring.inspect(drawing, display) : Result{ready};
}
}
