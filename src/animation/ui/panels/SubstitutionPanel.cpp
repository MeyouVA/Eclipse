#include "animation/ui/panels/SubstitutionPanel.h"
#include <algorithm>
#include <optional>
#include <utility>

#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSlider>
#include <QPainter>
#include <QVBoxLayout>
#include <QToolButton>

#include "model/document/Commands.h"
#include "canvas/Canvas.h"

static constexpr int kThumbWidth = 80;
static constexpr int kThumbHeight = 60;

// The drawing alone, on white, as large as it fits.
static QIcon thumbnail(Scene const& scene, Drawing const& drawing)
{
    QPixmap pixmap(kThumbWidth, kThumbHeight);
    pixmap.fill(Qt::white);
    QRectF const bounds = drawing.bounds();
    if (!bounds.isEmpty()) {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        double const scale = std::min((kThumbWidth - 8) / bounds.width(), (kThumbHeight - 8) / bounds.height());
        painter.translate(kThumbWidth / 2.0, kThumbHeight / 2.0);
        painter.scale(scale, scale);
        painter.translate(-bounds.center());
        Canvas::paintDrawing(painter, scene, drawing, 1.0);
    }
    // The same picture when selected: the default would tint it.
    QIcon icon;
    icon.addPixmap(pixmap, QIcon::Normal);
    icon.addPixmap(pixmap, QIcon::Selected);
    return icon;
}

namespace {
class SubstitutionTiles final : public QListWidget {
public:
    using QListWidget::QListWidget;

    bool takeReturnActivation(QListWidgetItem const* item)
    {
        auto const intended = std::exchange(m_returnTile, QPersistentModelIndex{});
        return intended.isValid() && intended == currentIndex() && item == currentItem();
    }

    void restorePressSelection()
    {
        if (!m_press || (m_press->hadCurrent && !m_press->current.isValid()))
            return;
        QItemSelection selected;
        for (auto const& index : m_press->selected) {
            if (!index.isValid())
                return;
            selected.select(index, index);
        }
        selectionModel()->setCurrentIndex(m_press->current, QItemSelectionModel::NoUpdate);
        selectionModel()->select(selected, QItemSelectionModel::ClearAndSelect);
        horizontalScrollBar()->setValue(m_press->horizontal);
        verticalScrollBar()->setValue(m_press->vertical);
    }

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && ownsReturn(*static_cast<QKeyEvent*>(event))) {
            event->accept();    // Confirm a tile instead of arming the window's playback shortcut.
            return true;
        }
        return QListWidget::event(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (!ownsReturn(*event)) {
            QListWidget::keyPressEvent(event);
            return;
        }
        auto const* tile = currentItem();
        if (!event->isAutoRepeat() && tile && tile->isSelected() && !tile->isHidden()
            && tile->flags().testFlag(Qt::ItemIsEnabled) && viewport()->visibleRegion().intersects(visualItemRect(tile))) {
            QScopedValueRollback const confirming(m_returnTile, QPersistentModelIndex(currentIndex()));
            QListWidget::keyPressEvent(event);
        }
        event->accept();
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->type() == QEvent::MouseButtonPress)
            rememberPress(*event);
        QListWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        rememberPress(*event);
        QListWidget::mouseDoubleClickEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        QListWidget::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton)
            m_press.reset();
    }

private:
    bool ownsReturn(QKeyEvent const& event) const
    {
        return hasFocus() && viewport()->isVisible() && !viewport()->visibleRegion().isEmpty()
               && (event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter)
               && (event.modifiers() == Qt::NoModifier || event.modifiers() == Qt::KeypadModifier);
    }

    void rememberPress(QMouseEvent const& event)
    {
        if (event.button() == Qt::LeftButton) {
            // A refused click must keep even a previously browsed, non-exposed tile.
            m_press.emplace();
            m_press->current = currentIndex();
            m_press->hadCurrent = m_press->current.isValid();
            for (auto const& index : selectionModel()->selectedIndexes())
                m_press->selected.append(QPersistentModelIndex(index));
            m_press->horizontal = horizontalScrollBar()->value();
            m_press->vertical = verticalScrollBar()->value();
        }
    }

    struct PressSelection {
        QPersistentModelIndex current;
        QList<QPersistentModelIndex> selected;
        int horizontal = 0, vertical = 0;
        bool hadCurrent = false;
    };
    std::optional<PressSelection> m_press;
    QPersistentModelIndex m_returnTile;
};
}

SubstitutionPanel::SubstitutionPanel(Document* document, QWidget* parent) : QWidget(parent), m_document(document)
{
    auto* const tiles = new SubstitutionTiles(this);
    m_list = tiles;
    m_list->setViewMode(QListView::IconMode);
    m_list->setIconSize(QSize(kThumbWidth, kThumbHeight));
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setSpacing(4);
    m_list->setToolTip(tr("Click a drawing or select it and press Enter to show it on the current frame."));
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("SubstitutionSearch"));
    m_search->setPlaceholderText(tr("Search"));
    m_search->setClearButtonEnabled(true);
    m_name = new QLabel(this);
    m_name->setObjectName(QStringLiteral("SubstitutionLayer"));
    m_size = new QSlider(Qt::Horizontal, this);
    m_size->setObjectName(QStringLiteral("SubstitutionSize"));
    m_size->setRange(50, 250);
    m_size->setValue(100);
    m_size->setFixedWidth(110);
    m_size->setToolTip(tr("How big the pictures of the drawings are."));
    m_moveUp = new QToolButton(this);
    m_moveUp->setObjectName(QStringLiteral("SubstitutionUp"));
    m_moveUp->setText(tr("Up"));
    m_moveUp->setToolTip(tr("Move Drawing Up: the drawing chosen one place earlier in the layer's list."));
    m_moveDown = new QToolButton(this);
    m_moveDown->setObjectName(QStringLiteral("SubstitutionDown"));
    m_moveDown->setText(tr("Down"));
    m_moveDown->setToolTip(tr("Move Drawing Down: the drawing chosen one place later in the layer's list."));
    auto move = [this](int direction) {
        int const drawing = drawingForReorder();
        if (drawing < 0)
            return;

        int const layer = m_layer, frame = m_frame;
        auto const& layers = m_document->scene().layers;
        if (layer < 0 || layer >= layers.size() || drawing >= layers[layer].drawings.size())
            return;
        int const owner = layers[layer].id;
        auto const identity = layers[layer].drawings[drawing].editIdentity;
        if (!m_document->moveDrawing(layer, drawing, direction) || m_layer != layer || m_frame != frame)
            return;

        // The change rebuilds the list around the on-frame exposure. Keep the
        // exact drawing just moved selected for another deliberate order step.
        auto const& current = m_document->scene().layers;
        int const moved = drawing + direction;
        if (layer >= current.size() || current[layer].id != owner || moved < 0
            || moved >= current[layer].drawings.size() || current[layer].drawings[moved].editIdentity != identity)
            return;
        if (auto* const tile = m_list->item(moved + 1); tile && !tile->isHidden() && tile->data(Qt::UserRole).toInt() == moved)
            m_list->setCurrentItem(tile);
    };
    connect(m_moveUp, &QToolButton::clicked, this, [move] { move(-1); });
    connect(m_moveDown, &QToolButton::clicked, this, [move] { move(+1); });
    connect(m_list, &QListWidget::currentItemChanged, this, &SubstitutionPanel::updateReorderButtons);
    QHBoxLayout* const foot = new QHBoxLayout;
    foot->addWidget(m_moveUp);
    foot->addWidget(m_moveDown);
    foot->addWidget(m_name, 1);
    foot->addWidget(m_size);
    QVBoxLayout* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addWidget(m_search);
    layout->addWidget(m_list, 1);
    layout->addLayout(foot);
    connect(m_search, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(m_size, &QSlider::valueChanged, this, [this](int percent) {
        m_list->setIconSize(QSize(kThumbWidth * percent / 100, kThumbHeight * percent / 100));
    });

    auto const exposeTile = [this, tiles](QListWidgetItem* item, bool pointer) {
        if (m_rebuilding || !item || item->isHidden())
            return;
        bool valid = false;
        int const drawing = item->data(Qt::UserRole).toInt(&valid);
        auto const& scene = m_document->scene();
        if (!valid || m_layer < 0 || m_layer >= scene.layers.size() || m_frame < 0 || m_frame >= scene.frameCount())
            return;
        auto const& track = scene.layers[m_layer];
        if (drawing < Layer::kNoDrawing || drawing >= track.drawings.size() || drawing == track.drawingAt(m_frame))
            return;
        if (m_allowsExposureEdit && !m_allowsExposureEdit(m_layer, m_frame)) {
            if (pointer)
                tiles->restorePressSelection();
            return;
        }
        if (drawing >= 0)
            m_document->substituteDrawing(m_layer, m_frame, drawing);
        else
            m_document->clearCell(m_layer, m_frame);    // No Exposure: nothing is shown on the frame
    };
    connect(tiles, &QListWidget::itemClicked, this, [exposeTile](QListWidgetItem* item) {
        exposeTile(item, true);
    });
    connect(tiles, &QListWidget::itemActivated, this, [tiles, exposeTile](QListWidgetItem* item) {
        if (tiles->takeReturnActivation(item))
            exposeTile(item, false);
    });
    connect(m_document, &Document::changed, this, &SubstitutionPanel::rebuild);
    rebuild();
}

void SubstitutionPanel::setExposureEditGuard(std::function<bool(int, int)> allowsEdit)
{
    m_allowsExposureEdit = std::move(allowsEdit);
}

int SubstitutionPanel::count() const
{
    return std::max(0, m_list->count() - 1);    // the first tile is No Exposure
}

// A dark tile with a cross: the frame shows no drawing.
static QIcon noExposureIcon()
{
    QPixmap pixmap(kThumbWidth, kThumbHeight);
    pixmap.fill(QColor(14, 14, 14));
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(150, 150, 150), 1.5));
    double const m = std::min(kThumbWidth, kThumbHeight) * 0.22;
    p.drawLine(QPointF(kThumbWidth / 2.0 - m, kThumbHeight / 2.0 - m), QPointF(kThumbWidth / 2.0 + m, kThumbHeight / 2.0 + m));
    p.drawLine(QPointF(kThumbWidth / 2.0 + m, kThumbHeight / 2.0 - m), QPointF(kThumbWidth / 2.0 - m, kThumbHeight / 2.0 + m));
    QIcon icon;
    icon.addPixmap(pixmap, QIcon::Normal);
    icon.addPixmap(pixmap, QIcon::Selected);
    return icon;
}

void SubstitutionPanel::setCurrentCell(int layer, int frame)
{
    bool const layerChanged = layer != m_layer;
    m_layer = layer;
    m_frame = frame;
    if (layerChanged) {
        rebuild();
        return;
    }
    // Same drawings, another frame: only which one is shown changes.
    Scene const& scene = m_document->scene();
    int const shown = m_layer >= 0 && m_layer < scene.layers.size() ? scene.layers[m_layer].drawingAt(m_frame) : Layer::kNoDrawing;
    m_rebuilding = true;
    m_list->setCurrentRow(shown + 1);  // the first tile is No Exposure: an empty frame picks it
    m_rebuilding = false;
    updateReorderButtons();
}

void SubstitutionPanel::rebuild()
{
    Scene const& scene = m_document->scene();
    m_rebuilding = true;
    m_list->clear();
    if (m_layer >= 0 && m_layer < scene.layers.size()) {
        Layer const& layer = scene.layers[m_layer];
        QListWidgetItem* const none = new QListWidgetItem(noExposureIcon(), tr("No Exposure"), m_list);
        none->setData(Qt::UserRole, -1);
        for (int i = 0; i < layer.drawings.size(); ++i) {
            QListWidgetItem* const item = new QListWidgetItem(thumbnail(scene, layer.drawings[i]), layer.drawingLabel(i), m_list);
            item->setData(Qt::UserRole, i);
        }
        m_list->setCurrentRow(layer.drawingAt(m_frame) + 1);
        m_name->setText(layer.name);
    } else {
        m_name->clear();
    }
    m_rebuilding = false;
    filter();
}

// The tiles of the drawings whose name has what is typed in the search box; No Exposure stays.
void SubstitutionPanel::filter()
{
    QString const wanted = m_search->text().trimmed();
    for (int row = 1; row < m_list->count(); ++row)
        m_list->item(row)->setHidden(!wanted.isEmpty() && !m_list->item(row)->text().contains(wanted, Qt::CaseInsensitive));
    updateReorderButtons();
}

int SubstitutionPanel::drawingForReorder() const
{
    // Filtering can hide the current tile without clearing it. Scrolling
    // past a tile does not hide it and should not change the chosen drawing.
    auto const* const item = m_list->currentItem();
    if (m_rebuilding || !item || item->isHidden())
        return -1;
    bool valid = false;
    int const drawing = item->data(Qt::UserRole).toInt(&valid);
    return valid ? drawing : -1;
}

void SubstitutionPanel::updateReorderButtons()
{
    if (m_rebuilding)
        return;  // Do not temporarily disable a focused button while its list rebuilds.
    bool const enabled = drawingForReorder() >= 0;
    m_moveUp->setEnabled(enabled);
    m_moveDown->setEnabled(enabled);
}

void SubstitutionPanel::setThumbnailScale(int percent)
{
    m_size->setValue(std::clamp(percent, 50, 250));
}

int SubstitutionPanel::thumbnailScale() const
{
    return m_size->value();
}
