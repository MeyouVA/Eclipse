// Eclipse - a read-only inspector for the selected drawing's routes to a Display.
#include "animation/ui/views/NodeView.h"
#include "animation/ui/window/ElidedLabel.h"

#include "model/document/Commands.h"
#include "model/scene/NodeImageTrace.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QScreen>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
QString boundedName(QString const& name, qsizetype limit)
{
    return name.size() <= limit ? name : name.first(limit - 1) + QChar(0x2026);
}
}

void NodeView::onActionTraceToDisplay()
{
    namespace Trace = NodeImageTrace;
    Scene const& scene = m_document->scene();
    NodeGraph const& graph = scene.graph;
    QDialog dialog(window());
    dialog.setObjectName(QStringLiteral("NodeTraceDisplayDialog"));
    dialog.setWindowTitle(tr("Trace to Display"));
    auto* const column = new QVBoxLayout(&dialog);
    auto const plain = [&dialog, column](QString const& name, QString const& message) {
        auto* const label = new QLabel(message, &dialog);
        label->setObjectName(name);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        column->addWidget(label);
        return label;
    };
    auto const close = [&dialog, column] {
        auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        column->addWidget(buttons);
    };
    auto const explain = [&](QString const& help) {
        plain(QStringLiteral("NodeTraceSummary"), help);
        close();
        dialog.resize(QSize(398, 130).boundedTo(screen()->availableGeometry().size() - QSize(24, 32)));
        dialog.exec();
    };

    if (!graphMode()) {
        explain(tr("Trace to Display uses the scene's wired Node View. The current layer stack was not converted or changed."));
        return;
    }
    if (m_document->insideSymbol()) {
        explain(tr("Leave symbol editing to inspect the scene's Displays."));
        return;
    }
    if (graph.nodes.size() > Trace::maxNodes) {
        explain(tr("This graph is too large to inspect without evaluating the scene."));
        return;
    }
    auto const picked = pickedGraphNodes();
    auto const* source = picked.size() == 1 ? graph.node(picked.front()) : nullptr;
    int const layerIndex = source && source->kind == GraphNode::LayerNode ? scene.layerIndex(source->layer) : -1;
    if (!source || source->group != graphGroup() || source->symbolLayer || layerIndex < 0
        || scene.layers[layerIndex].kind != Layer::DrawingLayer || scene.layers[layerIndex].showsSymbol()) {
        explain(tr("Select exactly one ordinary drawing node in the current group, then open Trace to Display again."));
        return;
    }
    int const sceneOutput = graph.display();
    if (!sceneOutput) {
        explain(tr("This graph has no top-level Display to inspect."));
        return;
    }
    int const sourceId = source->id;
    auto const nodeTag = [&](GraphNode const& node, qsizetype length) {
        return tr("#%1 %2").arg(node.id).arg(boundedName(graphNodeName(node), length));
    };
    QHash<int, GraphNode const*> nodes;
    nodes.reserve(graph.nodes.size());
    for (auto const& node : graph.nodes)
        nodes.insert(node.id, &node);
    QHash<int, QString> fullPaths;
    auto const path = [&](int id) {
        auto const known = fullPaths.constFind(id);
        if (known != fullPaths.cend())
            return *known;
        QStringList trail;
        int at = id;
        for (int guard = 0; at && guard < 64; ++guard) {
            auto const* node = nodes.value(at);
            if (!node)
                break;
            trail.prepend(nodeTag(*node, 256));
            at = node->group;
        }
        auto const full = trail.join(QStringLiteral(" / "));
        fullPaths.insert(id, full);
        return full;
    };
    auto* const sourceLabel = new ElidedLabel(&dialog);
    sourceLabel->setObjectName(QStringLiteral("NodeTraceSource"));
    sourceLabel->setTextFormat(Qt::PlainText);
    sourceLabel->setWidthMode(ElidedLabel::WidthMode::Readout);
    auto const prefix = tr("Drawing: #%1").arg(sourceId);
    sourceLabel->setFullText(tr("Drawing: %1").arg(nodeTag(*source, 256)),
        QStringLiteral("<span>%1</span>").arg(path(sourceId).toHtmlEscaped()), prefix, prefix);
    sourceLabel->setAccessibleDescription(path(sourceId));
    column->addWidget(sourceLabel);
    auto* const destinationLabel = plain(QStringLiteral("NodeTraceDisplayLabel"), tr("Trace to:"));
    auto* const destination = new QComboBox(&dialog);
    destinationLabel->setBuddy(destination);
    destination->setObjectName(QStringLiteral("NodeTraceDisplayPicker"));
    destination->setAccessibleName(tr("Choose the exact top-level Display"));
    destination->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    destination->setMinimumContentsLength(23);
    destination->view()->setTextElideMode(Qt::ElideRight);
    destination->addItem(tr("Choose a Display"), 0);
    QFontMetrics const metrics(destination->font());
    int const textWidth = qBound(80, screen()->availableGeometry().width() - 64, 420);
    for (auto const& node : graph.nodes) {
        if (node.kind != GraphNode::Display || node.group)
            continue;
        QString const role = node.id == sceneOutput ? tr("Scene output") : tr("Other Display");
        auto const stem = tr("%1: #%2").arg(role).arg(node.id);
        auto const name = boundedName(graphNodeName(node), 256);
        auto const shown = metrics.elidedText(name, Qt::ElideRight, qMax(0, textWidth - metrics.horizontalAdvance(stem + u' ')));
        destination->addItem(stem + u' ' + shown, node.id);
        int const row = destination->count() - 1;
        auto const full = tr("%1: %2").arg(role, nodeTag(node, 256));
        destination->setItemData(row, QStringLiteral("<span>%1</span>").arg(full.toHtmlEscaped()), Qt::ToolTipRole);
        destination->setItemData(row, full, Qt::AccessibleTextRole);
    }
    column->addWidget(destination);
    auto* const summary = plain(QStringLiteral("NodeTraceSummary"), tr("Choose a Display to inspect its wiring. This will not switch the scene output."));
    auto* const rows = new QTreeWidget(&dialog);
    rows->setObjectName(QStringLiteral("NodeTraceLinks"));
    rows->setAccessibleName(tr("Trace connections, listed from the Display back toward the drawing"));
    rows->setHeaderLabels({tr("From"), tr("To"), tr("Connection")});
    rows->setRootIsDecorated(false);
    rows->setUniformRowHeights(true);
    rows->setMinimumHeight(80);
    rows->header()->setSectionResizeMode(QHeaderView::Stretch);
    rows->header()->setMinimumSectionSize(60);
    column->addWidget(rows, 1);
    plain(QStringLiteral("NodeTraceVisibilityDisclaimer"),
          tr("Wiring only, listed from the Display back toward the drawing. This does not render or test exposure, visibility, masks, solo, or effects."));
    close();

    auto const showPort = [&](QTreeWidgetItem& item, int columnIndex, Trace::Port const& port) {
        auto const* node = nodes.value(port.node);
        if (!node)
            return;
        auto const side = port.output ? tr("Out %1").arg(port.index + 1) : tr("In %1").arg(port.index + 1);
        auto const cell = tr("%1 · %2").arg(side, nodeTag(*node, 74));
        QString full = tr("%1 · %2").arg(side, path(port.node));
        if (port.output) {
            if (auto const custom = node->portNames.value(port.index); !custom.isEmpty())
                full += tr(" (%1)").arg(boundedName(custom, 100));
        }
        item.setText(columnIndex, cell);
        item.setToolTip(columnIndex, QStringLiteral("<span>%1</span>").arg(full.toHtmlEscaped()));
        item.setData(columnIndex, Qt::AccessibleTextRole, full);
        item.setData(columnIndex, Qt::UserRole, port.node);
        item.setData(columnIndex, Qt::UserRole + 1, port.index);
        item.setData(columnIndex, Qt::UserRole + 2, port.output);
    };
    bool live = true;
    auto const invalidate = [&] {
        live = false;
        destination->setEnabled(false);
        rows->clear();
        summary->setText(tr("The scene or history changed. Close and reopen this trace to select the current drawing and Display."));
    };
    connect(m_document, &Document::changed, &dialog, invalidate);
    connect(m_document, &Document::resetDone, &dialog, invalidate);
    connect(m_document, &Document::levelChanged, &dialog, invalidate);
    connect(m_document->undoStack(), &QUndoStack::indexChanged, &dialog, invalidate);
    connect(destination, &QComboBox::currentIndexChanged, &dialog, [&] {
        if (!live)
            return;
        rows->clear();
        int const display = destination->currentData().toInt();
        if (!display) {
            summary->setText(tr("Choose a Display to inspect its wiring. This will not switch the scene output."));
            return;
        }
        auto const result = Trace::inspect(graph, sourceId, display);
        QString message;
        switch (result.status) {
        case Trace::Status::ImageRoute:
            message = result.wires == 1 ? tr("Picture wiring reaches this Display through one cable.")
                                        : tr("Picture wiring reaches this Display through %1 cables.").arg(result.wires);
            if (result.moreUninspected)
                message += QStringLiteral(" ") + tr("Other branches through unsupported operations are not shown.");
            break;
        case Trace::Status::MatteOnly:
            message = tr("Only a matte or reference connection reaches this Display; it is not a picture route.");
            break;
        case Trace::Status::NoRoute:
            message = tr("No picture route connects this drawing to the chosen Display.");
            break;
        case Trace::Status::Unsupported:
            message = tr("This trace crosses an unsupported operation or a cycle. No picture route can be confirmed.");
            break;
        case Trace::Status::Invalid:
            message = tr("The graph contains invalid or ambiguous wiring. No picture route can be confirmed.");
            break;
        case Trace::Status::TooLarge:
            message = tr("This graph is too large for the bounded trace. No picture route can be confirmed.");
            break;
        }
        if (result.totalSteps > result.steps.size())
            message += QStringLiteral(" ") + tr("Showing %1 of %2 routing links.").arg(result.steps.size()).arg(result.totalSteps);
        summary->setText(message);
        for (auto const& step : result.steps) {
            auto* const item = new QTreeWidgetItem(rows);
            showPort(*item, 0, step.from);
            showPort(*item, 1, step.to);
            item->setData(2, Qt::UserRole, int(step.link));
            switch (step.link) {
            case Trace::Link::Cable:        item->setText(2, tr("Cable")); break;
            case Trace::Link::IntoGroup:    item->setText(2, tr("Into group")); break;
            case Trace::Link::OutOfGroup:   item->setText(2, tr("Out of group")); break;
            case Trace::Link::Bypass:       item->setText(2, tr("First input bypass")); break;
            case Trace::Link::Matte:        item->setText(2, tr("Matte / reference")); break;
            case Trace::Link::Relay:
            case Trace::Link::Uninspected: break;
            }
        }
    });
    dialog.resize(QSize(648, 432).boundedTo(screen()->availableGeometry().size() - QSize(24, 32)));
    destination->setFocus();
    dialog.exec();
}
