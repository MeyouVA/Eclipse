// Eclipse - the Node View controls and viewport geometry.
#include "animation/ui/views/NodeView.h"
#include "actions/theme/InterfaceColours.h"
#include "animation/ui/window/ElidedLabel.h"
#include "model/document/Commands.h"

#include <QAction>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>


namespace {
class NodeMenuButton final : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        auto const mods = event->modifiers() & ~Qt::KeypadModifier;
        int const key = event->key();
        if (mods == Qt::NoModifier && (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Down)) {
            event->accept();
            if (!event->isAutoRepeat())
                showMenu();
            return;
        }
        // An unhandled arrow here would otherwise reach the graph and move its selection.
        if ((mods == Qt::NoModifier || mods == Qt::ShiftModifier)
            && (key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down)) {
            event->accept();
            return;
        }
        QToolButton::keyPressEvent(event);
    }
};

class NavigationFooter final : public QWidget {
public:
    using QWidget::QWidget;

    void setFindControls(QHBoxLayout* row, QLineEdit* editor, ElidedLabel* feedback, QToolButton* add, QString const& shortCaption)
    {
        m_findRow = row;
        m_editor = editor;
        m_findFeedback = feedback;
        m_addNode = add;
        m_findSpacing = row->spacing();
        m_fullAdd = add->text();
        m_shortAdd = shortCaption;
    }

    void addViewMenu(QHBoxLayout* row, std::array<QToolButton*, 5> commands,
                     std::array<QString, 5> labels, QString const& name, QString const& tip,
                     QString const& longCaption, QString const& shortCaption)
    {
        m_row = row;
        m_commands = commands;
        m_spacing = row->spacing();
        m_longCaption = longCaption;
        m_shortCaption = shortCaption;

        m_viewMenu = new NodeMenuButton(this);
        m_viewMenu->setObjectName(QStringLiteral("NodeViewControlsButton"));
        m_viewMenu->setText(longCaption);
        m_viewMenu->setAccessibleName(name);
        m_viewMenu->setToolTip(tip);
        m_viewMenu->setFocusPolicy(Qt::StrongFocus);
        m_viewMenu->setPopupMode(QToolButton::InstantPopup);
        auto* const menu = new QMenu(m_viewMenu);
        menu->setObjectName(QStringLiteral("NodeViewControlsMenu"));
        menu->setAccessibleName(name);
        m_viewMenu->setMenu(menu);
        for (size_t i = 0; i < commands.size(); ++i) {
            if (i == 2)
                menu->addSeparator();
            auto* const action = menu->addAction(labels[i]);
            connect(action, &QAction::triggered, commands[i], &QToolButton::click);
            if (commands[i] == zoomReset())
                m_resetAction = action;
        }
        row->insertWidget(0, m_viewMenu);
        m_viewMenu->hide();
    }

    void fitViewControls(int outerWidth, QString const& widestZoom)
    {
        fitFindControls(outerWidth);
        auto const outer = layout()->contentsMargins();
        auto const inner = m_row->contentsMargins();
        int const room = outerWidth - outer.left() - outer.right() - inner.left() - inner.right();
        int spacing = m_spacing;
        bool compact = false;
        // Missing-glyph metrics aren't evidence that the direct controls won't fit.
        if (zoomReset()->fontMetrics().inFont(QChar(u'0'))) {
            int needed = 0;
            for (auto const* const button : m_commands)
                needed += button == zoomReset() ? fitWidth(button, widestZoom) : button->sizeHint().width();

            // Reduce gaps before moving controls into the menu. Budget the widest readout.
            int const gaps = int(m_commands.size()) - 1;
            int const fit = (room - needed) / gaps;
            compact = fit < 1;
            if (!compact)
                spacing = std::min(m_spacing, fit);
        }
        m_row->setSpacing(spacing);
        if (compact)
            m_viewMenu->setText(room >= fitWidth(m_viewMenu, m_longCaption) ? m_longCaption : m_shortCaption);
        if (m_viewMenu->isHidden() != compact)
            return;

        if (compact) {
            bool const ownsFocus = std::any_of(m_commands.cbegin(), m_commands.cend(), [](QToolButton const* b) { return b->hasFocus(); });
            m_viewMenu->show();
            if (ownsFocus)
                m_viewMenu->setFocus(Qt::OtherFocusReason);
            for (auto* const button : m_commands)
                button->hide();
        } else {
            for (auto* const button : m_commands)
                button->show();
            if (m_viewMenu->hasFocus())
                m_commands.front()->setFocus(Qt::OtherFocusReason);
            m_viewMenu->hide();
        }
    }

    void setZoomReadout(QString const& resetText, QString const& description)
    {
        m_resetAction->setText(resetText);
        m_viewMenu->setAccessibleDescription(description);
    }

protected:
    bool event(QEvent* event) override
    {
        // A submitted result or a cleared query can change what fits without a viewport resize.
        if (event->type() == QEvent::LayoutRequest)
            fitFindControls(width());
        return QWidget::event(event);
    }

private:
    void fitFindControls(int outerWidth)
    {
        if (!m_addNode)
            return;
        QString caption = m_fullAdd;
        int spacing = m_findSpacing;
        if (m_addNode->fontMetrics().inFont(QChar(u'+'))) {
            auto const outer = layout()->contentsMargins();
            auto const inner = m_findRow->contentsMargins();
            bool const hasResult = !m_findFeedback->isHidden();
            int const gaps = hasResult ? 2 : 1;
            int const result = hasResult ? std::min(m_findFeedback->maximumWidth(), m_findFeedback->sizeHint().width()) : 0;
            int const room = outerWidth - outer.left() - outer.right() - inner.left() - inner.right()
                - m_editor->minimumSizeHint().width() - result;
            if (room - gaps * spacing < fitWidth(m_addNode, m_fullAdd)) {
                caption = m_shortAdd;
                if (room - gaps * spacing < fitWidth(m_addNode, caption)) {
                    caption = QStringLiteral("+");
                    spacing = std::clamp((room - fitWidth(m_addNode, caption)) / gaps, 1, m_findSpacing);
                }
            }
        }
        if (caption != m_addNode->text())
            m_addNode->setText(caption);
        if (spacing != m_findRow->spacing())
            m_findRow->setSpacing(spacing);
    }

    QToolButton const* zoomReset() const { return m_commands[3]; }
    static int fitWidth(QToolButton const* button, QString const& newText)
    {
        auto const metrics = button->fontMetrics();
        auto width = [&metrics](QString const& text) { return metrics.size(Qt::TextShowMnemonic, text).width(); };
        return std::max(button->minimumWidth(), button->sizeHint().width() + width(newText) - width(button->text()));
    }

    QHBoxLayout* m_findRow = nullptr;
    QLineEdit* m_editor = nullptr;
    ElidedLabel* m_findFeedback = nullptr;
    QToolButton* m_addNode = nullptr;
    int m_findSpacing = 0;
    QString m_fullAdd, m_shortAdd;
    QHBoxLayout* m_row = nullptr;
    std::array<QToolButton*, 5> m_commands{};
    int m_spacing = 0;
    QToolButton* m_viewMenu = nullptr;
    QAction* m_resetAction = nullptr;
    QString m_longCaption, m_shortCaption;
};
}

void NodeView::createNavigation()
{
    auto* const footer = new NavigationFooter(this);
    m_navigation = footer;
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
    footer->setFindControls(findRow, m_search, feedback, add, tr("Add"));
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
    footer->addViewMenu(frameRow, {m_frameAll, m_frameSelection, out, m_zoomReset, in},
                        {tr("Frame All"), tr("Frame Selection"), tr("Zoom Out"), tr("Reset Zoom"), tr("Zoom In")},
                        tr("Frame and zoom nodes"), tr("Frame the graph or selected nodes, or adjust the zoom."),
                        tr("Frame && Zoom"), tr("View"));
    m_navigation->setAccessibleDescription(tr("Use the wheel to zoom at the pointer. Hold Space and drag to pan."));
    updateZoomReadout();
    createGroupPicker();
}

void NodeView::resizeEvent(QResizeEvent*)
{
    m_frameAll->setText(width() < 280 ? tr("All") : tr("Frame All"));
    m_frameSelection->setText(width() < 280 ? tr("Selection") : tr("Frame Selection"));
    static_cast<NavigationFooter*>(m_navigation)->fitViewControls(width(), tr("%1%").arg(qRound(kMaxZoom * 100.0)));
    int const tall = m_navigation->sizeHint().height();
    m_navigation->setGeometry(0, height() - tall, width(), tall);
    updateGroupPicker();
}


QVector<NodeView::GroupStep> NodeView::groupTrail(bool wired) const
{
    return groupTrail(wired, wired ? m_graphGroup : m_groupId);
}

QVector<NodeView::GroupStep> NodeView::groupTrail(bool wired, int group) const
{
    QVector<GroupStep> trail;
    auto const& scene = m_document->scene();
    if (wired) {
        int id = group;
        for (int guard = 0; id && guard < 256; ++guard) {
            auto const* node = scene.graph.node(id);
            if (!node || node->kind != GraphNode::Group)
                break;
            trail << GroupStep{id, graphNodeName(*node)};
            id = node->group;
        }
    } else {
        int const index = group == 0 ? -1 : scene.layerIndex(group);
        int const valid = index >= 0 && scene.layers[index].kind == Layer::Group ? index : -1;
        for (int at = valid, guard = 0; at >= 0 && guard < 256; at = scene.parentIndex(at), ++guard)
            if (scene.layers[at].kind == Layer::Group)
                trail << GroupStep{scene.layers[at].id, scene.layers[at].name};
    }
    if (!trail.isEmpty()) {
        trail << GroupStep{0, tr("Top")};
        std::reverse(trail.begin(), trail.end());
    }
    return trail;
}

QVector<int> NodeView::groupPathIds(bool wired) const
{
    QVector<int> ids;
    for (auto const& group : groupTrail(wired))
        ids << group.id;
    if (ids.isEmpty())
        ids << 0;
    return ids;
}

bool NodeView::parentViewportMatches(ParentViewport const& saved) const
{
    return saved.wired == graphMode() && saved.childPath == groupPathIds(saved.wired);
}

bool NodeView::groupCardReachable(int id, double zoom, QPointF pan) const
{
    QRectF const card = nodeRectOf(id);
    if (card.isEmpty())
        return false;
    QPointF const centre = card.center();
    QPointF const at = toGraph(centre) * zoom + pan;
    if (!visibleRegion().contains(at.toPoint()) || connectionOverlayCovers(at) || magnifierRect().contains(at))
        return false;
    if (graphMode())
        return graphNodeAt(centre) == id;
    int const layer = m_document->scene().layerIndex(id);
    return layer >= 0 && nodeAt(centre) == layer;
}

void NodeView::drillIntoGroup(int id, bool wired)
{
    if (wired != graphMode())
        return;
    if (wired) {
        auto const* node = m_document->scene().graph.node(id);
        if (!node || node->kind != GraphNode::Group)
            return;
    }

    std::optional<ParentViewport> saved;
    if (groupCardReachable(id, m_zoom, m_pan)) {
        auto path = groupPathIds(wired);
        path << id;
        saved = ParentViewport{std::move(path), m_pan, size(), m_zoom, wired};
    }
    showGroup(id, wired);
    if (saved && parentViewportMatches(*saved))
        m_parentViewport = std::move(saved);
}

void NodeView::showGroup(int id, bool wired, ParentViewport const* saved)
{
    m_parentViewport.reset();
    if (wired) {
        auto const* node = m_document->scene().graph.node(id);
        m_graphGroup = node && node->kind == GraphNode::Group ? id : 0;
        m_graphNode = 0;
        m_graphCable = -1;
        m_graphPicked.clear();
    } else {
        m_groupId = id;
        m_layerPicked.clear();
        m_cable = -1;
    }
    updateGroupPicker();
    // Return once to a still-reachable working view; ordinary jumps and changed geometry still fit.
    if (saved && saved->size == size() && groupCardReachable(saved->childPath.last(), saved->zoom, saved->pan))
        restoreView(saved->zoom, saved->pan);
    else
        onActionResetView();
}

QString NodeView::groupPathText(QVector<GroupStep> const& trail, bool wired)
{
    QStringList names;
    for (auto const& step : trail)
        names << step.name;
    return names.join(wired ? QStringLiteral(" / ") : QStringLiteral("  /  "));
}

QRect NodeView::groupPickerRect(QRectF const& path) const
{
    QRect const available = path.toAlignedRect().intersected(QRect(0, 0, width(), m_navigation->geometry().top()));
    // Leave the existing one-level Up target intact, and never cover the bottom toolbar.
    if (available.width() < 58 || available.height() < 18)
        return {};
    return QRect(available.right() - 26, available.top() + 2, 24, available.height() - 4);
}

void NodeView::createGroupPicker()
{
    m_groupPicker = new NodeMenuButton(this);
    m_groupPicker->setObjectName(QStringLiteral("NodeGroupAncestors"));
    m_groupPicker->setText(QString(QChar(0x2026)));
    m_groupPicker->setAccessibleName(tr("Go to an ancestor group"));
    m_groupPicker->setFocusPolicy(Qt::StrongFocus);
    m_groupPicker->setPopupMode(QToolButton::InstantPopup);
    auto* const menu = new QMenu(m_groupPicker);
    menu->setObjectName(QStringLiteral("NodeGroupAncestorMenu"));
    menu->setAccessibleName(tr("Ancestor groups"));
    m_groupPicker->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        bool const wired = graphMode();
        auto const trail = groupTrail(wired);
        if (trail.isEmpty())
            return;
        int const current = trail.last().id;
        for (qsizetype i = 0; i + 1 < trail.size(); ++i) {
            auto const& step = trail[i];
            QString label = i == 0 ? step.name : tr("Level %1: %2").arg(i).arg(step.name);
            QAction* const action = menu->addAction(label.replace(u'&', QStringLiteral("&&")));
            connect(action, &QAction::triggered, this, [this, wired, current, target = step.id] {
                // A popup can outlive a rename, a different branch or an Undo.
                QTimer::singleShot(0, this, [this, wired, current, target] {
                    if (graphMode() != wired)
                        return;
                    auto const now = groupTrail(wired);
                    if (now.isEmpty() || now.last().id != current || target == current
                        || std::none_of(now.cbegin(), now.cend(), [target](GroupStep const& item) { return item.id == target; }))
                        return;
                    if (wired)
                        enterGraphGroup(target);
                    else
                        showLayerGroup(target);
                    setFocus(Qt::OtherFocusReason);
                });
            });
        }
    });
    updateGroupPicker();
}

void NodeView::updateGroupPicker()
{
    syncFindReceiptScope();
    if (!m_groupPicker)
        return;
    bool const wired = graphMode();
    auto const trail = groupTrail(wired);
    QRect const bounds = groupPickerRect(wired ? graphPathRect() : pathRect());
    bool const showing = !trail.isEmpty() && !bounds.isEmpty();
    if (showing)
        m_groupPicker->setGeometry(bounds);
    m_groupPicker->setVisible(showing);
    if (!showing) {
        m_groupPicker->setAccessibleDescription(QString());
        m_groupPicker->setToolTip(QString());
        return;
    }
    QString const full = groupPathText(trail, wired);
    m_groupPicker->setAccessibleDescription(tr("Current group: %1. Path: %2").arg(trail.last().name, full));
    m_groupPicker->setToolTip(QStringLiteral("<p>%1</p><p>%2</p>").arg(tr("Go to an ancestor group").toHtmlEscaped(), full.toHtmlEscaped()));
}

void NodeView::paintGroupPath(QPainter& painter, QRectF const& path, bool wired)
{
    auto const trail = groupTrail(wired);
    painter.save();
    painter.setFont(font());
    painter.setPen(QPen(QColor(24, 24, 24), 1));
    painter.setBrush(QColor(40, 118, 122));
    painter.drawRoundedRect(path, 4, 4);
    painter.setPen(QColor(245, 245, 245));

    QRectF text = path.adjusted(8.0, 0.0, -8.0, 0.0).intersected(this->rect());
    QRect const picker = groupPickerRect(path);
    if (!picker.isEmpty())
        text.setRight(std::min(text.right(), picker.left() - 5.0));
    QFontMetrics const metrics(painter.font());
    QString const up = QStringLiteral("\u2191  ");
    QString caption = up + groupPathText(trail, wired);
    if (!trail.isEmpty() && metrics.horizontalAdvance(caption) > text.width()) {
        // Keep the current context readable instead of clipping from the root.
        QString prefix = up + tr("Level %1: ").arg(trail.size() - 1);
        if (metrics.horizontalAdvance(prefix) * 2 > text.width())
            prefix = up;
        int const room = std::max(0, int(text.width()) - metrics.horizontalAdvance(prefix));
        caption = prefix + metrics.elidedText(trail.last().name, Qt::ElideMiddle, room);
    }
    painter.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, caption);
    painter.restore();
}

void NodeView::updateZoomReadout()
{
    int const percent = qRound(m_zoom * 100.0);
    m_zoomReset->setText(tr("%1%").arg(percent));
    m_zoomReset->setAccessibleName(tr("Zoom %1 percent. Reset to actual size.").arg(percent));
    static_cast<NavigationFooter*>(m_navigation)->setZoomReadout(tr("Reset Zoom (%1%)").arg(percent),
                                                               tr("Current zoom: %1%.").arg(percent));
}

void NodeView::restoreView(double zoom, QPointF pan)
{
    dismissNodeTooltip();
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
