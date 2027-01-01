#include "board/ui/BoardThumbnails.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardStage.h"
#include "board/model/BoardDocument.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/Theme.h"
#include "canvas/Canvas.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QCache>
#include <QContextMenuEvent>
#include <QDrag>
#include <QDropEvent>
#include <QPointer>
#include <QIcon>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QScrollBar>
#include <QStyle>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QWheelEvent>
#include <cmath>
#include <utility>

namespace {
constexpr auto panelMime = "application/x-eclipse-panel-index";
constexpr QSize thumbnailSize{168, 168};
constexpr QSize cardSize{204, 205};
constexpr int namesLockedRole = Qt::UserRole + 1;
constexpr int cardTitleRole = Qt::UserRole + 2;
constexpr int layerNamesRole = Qt::UserRole + 3;
constexpr int cardNamesRole = Qt::UserRole + 4;
constexpr int cardTimecodeRole = Qt::UserRole + 5;
constexpr int cardFramesRole = Qt::UserRole + 6;

class ThumbnailCard : public QStyledItemDelegate {
public:
    explicit ThumbnailCard(QListView* view)
        : QStyledItemDelegate(view), m_view(view),
          m_lock(Theme::icon(ActionManager::defaultDirectory(), QStringLiteral("timeline/lock"))) {}

    QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const&) const override { return cardSize; }

    void paint(QPainter* painter, QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
        painter->save();
        QRect const card = option.rect.adjusted(1, 1, -1, -1);
        bool const selected = option.state.testFlag(QStyle::State_Selected);
        // Ctrl-click can clear item selection without changing the panel that is open.
        bool const current = index == m_view->currentIndex();
        QColor const border = current ? option.palette.highlight().color() : option.palette.mid().color();
        QRect const inside = card.adjusted(5, 5, -5, -5);
        // One rounded card; the panel that is open has a thicker edge in the accent.
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(border, current ? 2.0 : 1.0));
        painter->setBrush(option.palette.alternateBase());
        painter->drawRoundedRect(QRectF(inside).adjusted(-1.0, -1.0, 1.0, 1.0), 5, 5);
        painter->setBrush(Qt::NoBrush);
        painter->setRenderHint(QPainter::Antialiasing, false);
        if (option.state.testFlag(QStyle::State_HasFocus)) {
            painter->setPen(QPen(option.palette.windowText().color(), 1, Qt::DashLine));
            painter->drawRect(inside.adjusted(-3, -3, 3, 3));
        }
        QRect title(inside.left() + 7, inside.top() + 1, inside.width() - 14, 17);
        if (index.data(namesLockedRole).toBool()) {
            m_lock.paint(painter, QRect(title.right() - 13, title.top() + 3, 14, 14));
            title.adjust(0, 0, -18, 0);
        }
        painter->setPen(option.palette.windowText().color());
        auto const& metrics = option.fontMetrics;
        QString heading = index.data(cardTitleRole).toString();
        QString duration = index.data(cardTimecodeRole).toString();
        constexpr int durationGap = 6;
        int durationWidth = metrics.horizontalAdvance(duration) + 1;
        // Give the duration its own space, with the same compact frame notation as the outline.
        if (metrics.horizontalAdvance(heading) + durationGap + durationWidth > title.width()) {
            duration = BoardThumbnails::tr("%1f").arg(index.data(cardFramesRole).toInt());
            durationWidth = metrics.horizontalAdvance(duration) + 1;
        }
        if (durationWidth + durationGap < title.width()) {
            QRect const durationArea(title.right() - durationWidth + 1, title.top(), durationWidth, title.height());
            painter->drawText(durationArea, Qt::AlignRight | Qt::AlignVCenter, duration);
            title.adjust(0, 0, -(durationWidth + durationGap), 0);
        }
        if (metrics.horizontalAdvance(heading) > title.width()) {
            auto const names = index.data(cardNamesRole).toStringList();
            QString const panel = names.value(1);
            QString const pair = BoardThumbnails::tr("%1 \u00b7 %2");
            int const sceneWidth = std::max(0, title.width() - metrics.horizontalAdvance(pair.arg(QString(), panel)));
            QString const scene = metrics.elidedText(names.value(0), Qt::ElideRight, sceneWidth);
            heading = scene.isEmpty() || scene == QStringLiteral("\u2026") ? panel : pair.arg(scene, panel);
        }
        painter->drawText(title, Qt::AlignVCenter, metrics.elidedText(heading, Qt::ElideRight, title.width()));
        auto const icon = index.data(Qt::DecorationRole).value<QIcon>();
        QRect const art(QPoint(inside.left() + 2, title.bottom() + 1), thumbnailSize);
        icon.paint(painter, art);
        painter->setPen(option.palette.mid().color());
        painter->drawRect(art.adjusted(0, 0, -1, -1));
        auto const layers = index.data(layerNamesRole).toStringList();
        for (int i = 0; i < std::min(5, int(layers.size())); ++i) {
            QRect const cell(art.right() + 2, art.top() + i * 24, 18, 23);
            bool const active = selected && i == 0;
            painter->fillRect(cell, active ? option.palette.highlight() : option.palette.button());
            painter->setPen((active ? option.palette.highlightedText() : option.palette.buttonText()).color());
            painter->drawText(cell, Qt::AlignCenter, option.fontMetrics.elidedText(layers[i], Qt::ElideRight, cell.width()));
        }
        painter->restore();
    }

private:
    QListView const* m_view;
    QIcon m_lock;
};
}

class BoardThumbnailModel : public QAbstractListModel {
public:
    BoardThumbnailModel(BoardDocument* document, QObject* parent) : QAbstractListModel(parent), m_document(document) {}

    void rebuild()
    {
        beginResetModel();
        m_rows.clear();
        m_icons.clear();
        auto const& project = m_document->project();
        m_spans = project.spans();
        auto const& shots = project.shots;
        for (int s = 0; s < shots.size(); ++s)
            for (int p = 0; p < shots[s].panels.size(); ++p)
                m_rows.push_back({s, p});
        endResetModel();
    }

    QPair<int, int> panel(int row) const { return m_rows.value(row, {-1, -1}); }
    int rowFor(int shot, int panel) const { return int(m_rows.indexOf({shot, panel})); }
    QModelIndex sceneEdge(int shot, bool after) const
    {
        auto const& shots = m_document->project().shots;
        return shot >= 0 && shot < shots.size()
            ? index(rowFor(shot, after ? int(shots[shot].panels.size()) - 1 : 0)) : QModelIndex();
    }
    int rowCount(QModelIndex const& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    Qt::DropActions supportedDragActions() const override { return Qt::MoveAction; }
    Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
    bool canDropMimeData(QMimeData const* mime, Qt::DropAction action, int, int, QModelIndex const&) const override
    {
        return action == Qt::MoveAction && mime->hasFormat(QLatin1String(panelMime));
    }

    void refresh(int shot, int panel)
    {
        int const row = rowFor(shot, panel);
        if (row >= 0) {
            m_icons.remove(row);
            emit dataChanged(index(row), index(row), {Qt::DecorationRole});
        }
    }

    void refreshAll()
    {
        m_icons.clear();
        if (!m_rows.isEmpty())
            emit dataChanged(index(0), index(int(m_rows.size()) - 1), {Qt::DecorationRole});
    }

    Qt::ItemFlags flags(QModelIndex const& index) const override
    {
        return QAbstractListModel::flags(index) | Qt::ItemIsDropEnabled
               | (index.isValid() ? Qt::ItemIsDragEnabled : Qt::NoItemFlags);
    }

    QVariant data(QModelIndex const& index, int role) const override
    {
        auto const [s, p] = panel(index.row());
        auto const& project = m_document->project();
        if (!index.isValid() || s < 0 || s >= project.shots.size() || p >= project.shots[s].panels.size())
            return {};
        auto const& shot = project.shots[s];
        auto const& panelData = shot.panels[p];
        if (role == namesLockedRole)
            return shot.namesLocked;
        QString const panelName = panelData.name.trimmed();
        if (role == layerNamesRole) {
            QStringList layers;
            for (auto const& layer : panelData.layers)
                layers.push_back(layer.name);
            return layers;
        }
        if (role == cardTitleRole || role == cardNamesRole) {
            QString const name = panelName.isEmpty() ? QString::number(p + 1) : panelName;
            if (role == cardNamesRole)
                return QStringList{shot.name, name};
            return BoardThumbnails::tr("%1 (%2/%3)").arg(shot.name, name).arg(shot.panels.size());
        }
        if (role == cardTimecodeRole)
            return Storyboard::duration(panelData.length, project.fps, true);
        if (role == cardFramesRole)
            return panelData.length;
        if (role == Qt::DisplayRole) {
            QString label = BoardThumbnails::tr("%1/%2").arg(p + 1).arg(shot.panels.size());
            if (!panelName.isEmpty())
                label = BoardThumbnails::tr("%1 (%2)").arg(panelName, label);
            return BoardThumbnails::tr("%1 · %2 · %3f").arg(shot.name, label).arg(panelData.length);
        }
        if (role == Qt::ToolTipRole) {
            QString tooltip = BoardThumbnails::tr("Scene %1, Panel %2 (%3 frames)")
                .arg(shot.name, QString::number(p + 1), QString::number(panelData.length));
            auto const& span = m_spans[index.row()];
            qint64 const first = BoardFrameNumbers::display(project.startFrame, span.start);
            qint64 const last = BoardFrameNumbers::display(project.startFrame, qint64(span.start) + span.length - 1);
            tooltip += QLatin1Char('\n') + (span.length == 1 ? BoardThumbnails::tr("Frame %1").arg(first)
                                                            : BoardThumbnails::tr("Frames %1\u2013%2").arg(first).arg(last));
            if (!panelName.isEmpty())
                tooltip += QLatin1Char('\n') + BoardThumbnails::tr("Panel name: %1").arg(panelName);
            if (!shot.sequence.isEmpty())
                tooltip += QLatin1Char('\n') + BoardThumbnails::tr("Sequence %1").arg(shot.sequence);
            if (!shot.act.isEmpty())
                tooltip += QLatin1Char('\n') + BoardThumbnails::tr("Act %1").arg(shot.act);
            if (shot.namesLocked)
                tooltip += QLatin1Char('\n') + BoardThumbnails::tr("Scene and panel names are locked.");
            tooltip += QLatin1Char('\n') + BoardThumbnails::tr("Drag to move a panel. Shift-drag to move the scene.");
            // A scene or panel is allowed to contain characters that look like HTML.
            if (Qt::mightBeRichText(tooltip)) {
                QString const escaped = tooltip.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
                return QStringLiteral("<qt><span style=\"white-space: pre-wrap;\">%1</span></qt>").arg(escaped);
            }
            return tooltip;
        }
        if (role != Qt::DecorationRole)
            return {};
        if (auto const* icon = m_icons.object(index.row()))
            return *icon;
        QPixmap image(thumbnailSize * 3);
        image.fill(QColor(238, 238, 238));
        double const scale = std::min(double(image.width()) / project.width, double(image.height()) / project.height);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.translate((image.width() - project.width * scale) / 2.0, (image.height() - project.height * scale) / 2.0);
        painter.scale(scale, scale);
        painter.setClipRect(QRectF(0, 0, project.width, project.height));
        Canvas::paintFrame(painter, boardPanelScene(project, s, p, BoardCamera::poseAt(panelData.camera, 0)), 0);
        QPen guide(QColor(177, 177, 177));
        guide.setCosmetic(true);
        painter.setPen(guide);
        painter.drawRect(QRectF(0, 0, project.width, project.height));
        painter.end();
        QIcon const icon(image.scaled(thumbnailSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        m_icons.insert(index.row(), new QIcon(icon));
        return icon;
    }

private:
    BoardDocument* m_document;
    QVector<QPair<int, int>> m_rows;
    QVector<BoardSpan> m_spans;
    mutable QCache<int, QIcon> m_icons{128};
};

BoardThumbnails::BoardThumbnails(BoardDocument* document, QWidget* parent)
    : QListView(parent), m_panels(new BoardThumbnailModel(document, this))
{
    setObjectName(QStringLiteral("BoardThumbnails"));
    // A right click can request commands without taking focus from a draft.
    setFocusPolicy(Qt::TabFocus);
    setModel(m_panels);
    setItemDelegate(new ThumbnailCard(this));
    setViewMode(QListView::IconMode);
    setWrapping(false);
    setMovement(QListView::Static);
    setUniformItemSizes(true);
    setIconSize(thumbnailSize);
    setGridSize(cardSize + QSize(16, 12));
    setViewportMargins(24, 12, 8, 3);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setDragDropMode(QAbstractItemView::DragDrop);
    // Drag and drop use the same scrolled viewport coordinates as indexAt().
    viewport()->setAcceptDrops(true);
    setDefaultDropAction(Qt::MoveAction);
    setDropIndicatorShown(false);
    setVertical(false);
    connect(selectionModel(), &QItemSelectionModel::currentChanged, this, [this](QModelIndex const& current) {
        auto const [shot, panel] = m_panels->panel(current.row());
        if (shot >= 0)
            emit panelSelected(shot, panel);
    });
}

void BoardThumbnails::setVertical(bool vertical)
{
    clearDropPreview();
    m_pixelWheelGesture = false;
    vertical = vertical && !m_overview;
    setFlow(vertical ? QListView::TopToBottom : QListView::LeftToRight);
    bool const grid = m_overview;
    setWrapping(grid);
    // Overview has no horizontal scrollbar: reflow its cards when the viewport gets narrower.
    setResizeMode(grid ? QListView::Adjust : QListView::Fixed);
    // A horizontal strip is always tall enough for a whole card, its margins and the scroll bar.
    int const strip = gridSize().height() + viewportMargins().top() + viewportMargins().bottom()
        + style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this) + 2 * frameWidth();
    setMinimumSize(vertical ? QSize(gridSize().width() + 16, 100) : QSize(0, strip));
    setHorizontalScrollBarPolicy(vertical || grid ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAlwaysOn);
    setVerticalScrollBarPolicy(vertical || grid ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
}

void BoardThumbnails::setOverview(bool overview)
{
    m_overview = overview;
    setVertical(flow() == QListView::TopToBottom);
}

void BoardThumbnails::rebuild()
{
    clearDropPreview();
    m_pixelWheelGesture = false;
    QSignalBlocker const block(selectionModel());
    m_panels->rebuild();
}

void BoardThumbnails::refreshAll() { m_panels->refreshAll(); }

void BoardThumbnails::selectPanel(int shot, int panel, bool reveal)
{
    QSignalBlocker const block(selectionModel());
    auto const index = m_panels->index(m_panels->rowFor(shot, panel));
    setCurrentIndex(index);
    if (reveal && index.isValid())
        scrollTo(index);
    else if (!reveal)
        viewport()->update();
}

void BoardThumbnails::refreshPanel(int shot, int panel) { m_panels->refresh(shot, panel); }

bool BoardThumbnails::panPixelWheel(QWheelEvent* wheel)
{
    bool const strip = flow() == QListView::LeftToRight && !isWrapping();
    auto* const rail = strip ? horizontalScrollBar() : verticalScrollBar();
    auto const phase = wheel->phase();
    auto const angle = wheel->angleDelta();
    bool const phased = phase != Qt::NoScrollPhase;
    if (wheel->modifiers() != Qt::NoModifier || wheel->buttons() != Qt::NoButton || state() == DraggingState
        || rail->minimum() == rail->maximum() || (!phased && !angle.isNull())) {
        m_pixelWheelGesture = false;
        return false;
    }
    if (phase == Qt::ScrollBegin)
        m_pixelWheelGesture = true;
    bool const ownsGesture = !phased || m_pixelWheelGesture;
    if (!phased || phase == Qt::ScrollEnd)
        m_pixelWheelGesture = false;

    auto const pixels = wheel->pixelDelta();
    auto const axis = angle.isNull() ? pixels : angle;
    auto const x = qAbs(qint64(axis.x()));
    auto const y = qAbs(qint64(axis.y()));
    // Match the native strip's vertical-only fallback and keep diagonal intent on one axis.
    int const distance = x > y && strip ? pixels.x() : y > x && (!strip || x == 0) ? pixels.y() : 0;
    if (!distance)
        return false;
    if (ownsGesture) {
        int const previous = rail->value();
        qint64 const target = qint64(previous) - distance;
        rail->setValue(int(std::clamp(target, qint64(rail->minimum()), qint64(rail->maximum()))));
        if (rail->value() != previous)
            emit precisionWheelScrolled();
    }
    wheel->accept();
    return true;
}

bool BoardThumbnails::viewportEvent(QEvent* event)
{
    auto const type = event->type();
    if (type == QEvent::Wheel && panPixelWheel(static_cast<QWheelEvent*>(event)))
        return true;
    if (type == QEvent::Leave || type == QEvent::Hide || type == QEvent::Move || type == QEvent::MouseButtonPress)
        m_pixelWheelGesture = false;
    if (type == QEvent::Hide || type == QEvent::Move || type == QEvent::Resize)
        clearDropPreview();
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick || type == QEvent::MouseButtonRelease) {
        auto* const mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::RightButton) {
            // Qt delivers the separate context event even though this press
            // and release must not select a card or start a native drag.
            mouse->accept();
            return true;
        }
        if (type == QEvent::MouseButtonPress)
            setFocus(Qt::MouseFocusReason);
    }
    return QListView::viewportEvent(event);
}

void BoardThumbnails::contextMenuEvent(QContextMenuEvent* event)
{
    if (event->reason() == QContextMenuEvent::Mouse)
        requestContext(indexAt(event->pos()), event->globalPos());
    else if (event->reason() == QContextMenuEvent::Keyboard && hasFocus())
        requestKeyboardContext();
    event->accept();
}

void BoardThumbnails::keyPressEvent(QKeyEvent* event)
{
    if ((event->key() == Qt::Key_Menu && event->modifiers() == Qt::NoModifier)
        || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
        if (!event->isAutoRepeat())
            requestKeyboardContext();
        event->accept();
        return;
    }
    QListView::keyPressEvent(event);
}

void BoardThumbnails::requestKeyboardContext()
{
    auto const index = currentIndex();
    QRect const visible = visualRect(index).intersected(viewport()->rect());
    QPoint const anchor = visible.isEmpty() ? viewport()->rect().center() : visible.bottomLeft() + QPoint(0, 1);
    requestContext(index, viewport()->mapToGlobal(anchor));
}

QPair<int, int> BoardThumbnails::panelAddress(QModelIndex const& index) const
{
    return index.isValid() && index.model() == m_panels ? m_panels->panel(index.row()) : qMakePair(-1, -1);
}

void BoardThumbnails::requestContext(QModelIndex const& index, QPoint const& anchor)
{
    auto const [shot, panel] = panelAddress(index);
    if (shot >= 0)
        emit panelContextRequested(shot, panel, QPersistentModelIndex(index), anchor);
}

void BoardThumbnails::startDrag(Qt::DropActions)
{
    auto const index = currentIndex();
    if (!index.isValid())
        return;
    auto* mime = new QMimeData;
    bool const whole = QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);
    mime->setData(QLatin1String(panelMime), QByteArray::number(index.row()) + (whole ? ":scene" : ":panel"));
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->setPixmap(index.data(Qt::DecorationRole).value<QIcon>().pixmap(thumbnailSize));
    // The model can reset inside QDrag's event loop; a saved row number could then mean a different panel.
    m_dragSource = index;
    QPointer<BoardThumbnails> const self(this);
    drag->exec(Qt::MoveAction);
    if (self) {
        clearDropPreview();
        m_dragSource = QPersistentModelIndex{};
    }
}

bool BoardThumbnails::acceptsDrag(QDropEvent const* event) const
{
    return m_dragSource.isValid() && event->source() == this && event->mimeData()->hasFormat(QLatin1String(panelMime));
}

void BoardThumbnails::dragEnterEvent(QDragEnterEvent* event)
{
    if (acceptsDrag(event))
        event->acceptProposedAction();
}

void BoardThumbnails::setDropPreviewAllowed(DropPreviewAllowed allowed)
{
    m_dropPreviewAllowed = std::move(allowed);
}

void BoardThumbnails::clearDropPreview()
{
    if (m_dropHover) {
        m_dropHover.reset();
        viewport()->update();
    }
}

void BoardThumbnails::dragMoveEvent(QDragMoveEvent* event)
{
    if (!acceptsDrag(event)) {
        clearDropPreview();
        return;
    }
    QListView::dragMoveEvent(event);
    event->acceptProposedAction();
    m_dropHover = DropHover{event->position().toPoint(),
        event->mimeData()->data(QLatin1String(panelMime)).endsWith(":scene")};
    viewport()->update();
}

void BoardThumbnails::dragLeaveEvent(QDragLeaveEvent* event)
{
    clearDropPreview();
    QListView::dragLeaveEvent(event);
}

void BoardThumbnails::scrollContentsBy(int dx, int dy)
{
    QListView::scrollContentsBy(dx, dy);
    if (m_dropHover)
        viewport()->update();
}

std::optional<BoardThumbnails::DropHit> BoardThumbnails::dropHit(QPoint point) const
{
    if (!m_dragSource.isValid() || m_panels->rowCount() == 0 || !viewport()->rect().contains(point))
        return std::nullopt;
    QModelIndex target = indexAt(point);
    bool const vertical = flow() == QListView::TopToBottom;
    if (!target.isValid()) {
        QRect const first = visualRect(m_panels->index(0));
        int const x = int(std::lround(double(point.x() - first.center().x()) / gridSize().width()));
        int const y = int(std::lround(double(point.y() - first.center().y()) / gridSize().height()));
        int const columns = std::max(1, viewport()->width() / gridSize().width());
        int const position = vertical ? y : isWrapping() ? std::max(0, y) * columns + std::clamp(x, 0, columns - 1) : x;
        int const row = std::clamp(position, 0, m_panels->rowCount() - 1);
        target = m_panels->index(row);
    }
    auto const source = panelAddress(m_dragSource);
    auto const destination = panelAddress(target);
    QRect const card = visualRect(target);
    if (source.first < 0 || destination.first < 0 || !card.intersects(viewport()->rect()))
        return std::nullopt;
    QPoint const middle = card.center();
    return DropHit{source, destination, card, vertical ? point.y() >= middle.y() : point.x() >= middle.x()};
}

void BoardThumbnails::dropEvent(QDropEvent* event)
{
    clearDropPreview();
    if (!acceptsDrag(event))
        return;
    auto const hit = dropHit(event->position().toPoint());
    if (!hit)
        return;
    bool const wholeScene = event->mimeData()->data(QLatin1String(panelMime)).endsWith(":scene");
    event->acceptProposedAction();
    emit panelDropped(hit->source.first, hit->source.second, hit->target.first, hit->target.second, hit->after, wholeScene);
}

void BoardThumbnails::paintEvent(QPaintEvent* event)
{
    QListView::paintEvent(event);
    if (model() && model()->rowCount(rootIndex()) == 0) {
        QPainter painter(viewport());
        painter.setPen(palette().color(QPalette::PlaceholderText));
        painter.drawText(viewport()->rect().adjusted(16, 8, -16, -8), Qt::AlignCenter | Qt::TextWordWrap,
                         tr("No panels yet. File > New Project starts a storyboard, File > Open Project goes on with one."));
        return;
    }
    if (!m_dropHover || !m_dropPreviewAllowed)
        return;
    auto const hit = dropHit(m_dropHover->point);
    bool const scene = m_dropHover->wholeScene;
    if (!hit || !m_dropPreviewAllowed(hit->source.first, hit->source.second,
            hit->target.first, hit->target.second, hit->after, scene))
        return;

    QRect const inner = viewport()->rect().adjusted(1, 1, -1, -1);
    QRect const edge = scene ? visualRect(m_panels->sceneEdge(hit->target.first, hit->after)) : hit->card;
    QRect const visibleEdge = edge.intersected(inner);
    bool const vertical = flow() == QListView::TopToBottom;
    int const extent = std::min(92, (vertical ? visibleEdge.width() : visibleEdge.height()) - 10);
    int const insertion = vertical ? (hit->after ? edge.bottom() + 4 : edge.top() - 4)
                                   : (hit->after ? edge.right() + 4 : edge.left() - 4);
    QRect const rule = vertical ? QRect(visibleEdge.center().x() - extent / 2, insertion - 3, extent, 7)
                               : QRect(insertion - 3, visibleEdge.center().y() - extent / 2, 7, extent);
    QPainter painter(viewport());
    QColor const accent = palette().color(QPalette::Highlight);
    if (extent >= 16 && inner.contains(rule)) {
        painter.fillRect(rule, Qt::black);
        painter.fillRect(rule.adjusted(1, 1, -1, -1), Qt::white);
        painter.fillRect(rule.adjusted(2, 2, -2, -2), accent);
        return;
    }

    // A clipped boundary is still a valid drop; label it instead of pointing at the middle of a scene.
    QString const caption = scene
        ? (hit->after ? tr("After Scene %1") : tr("Before Scene %1")).arg(hit->target.first + 1)
        : (hit->after ? tr("After Scene %1, Panel %2") : tr("Before Scene %1, Panel %2"))
            .arg(hit->target.first + 1).arg(hit->target.second + 1);
    QFont font = painter.font();
    font.setBold(true);
    painter.setFont(font);
    QFontMetrics const metrics(font);
    int const width = metrics.horizontalAdvance(caption) + 18;
    int const height = metrics.height() + 8;
    if (width > inner.width() || height > inner.height())
        return;
    QRect const exposed = hit->card.intersected(inner);
    int const left = std::clamp(exposed.center().x() - width / 2, inner.left(), inner.right() - width + 1);
    int const verticalAnchor = m_dropHover->point.y() <= exposed.center().y() ? exposed.bottom() - height - 4 : exposed.top() + 4;
    int const top = std::clamp(verticalAnchor, inner.top(), inner.bottom() - height + 1);
    QRect const badge(left, top, width, height);
    painter.fillRect(badge, Qt::white);
    painter.fillRect(badge.adjusted(1, 1, -1, -1), QColor(31, 33, 39));
    painter.fillRect(QRect(badge.left() + 1, badge.top() + 1, 3, badge.height() - 2), accent);
    painter.setPen(Qt::white);
    painter.drawText(badge.adjusted(4, 0, 0, 0), Qt::AlignCenter, caption);
}
