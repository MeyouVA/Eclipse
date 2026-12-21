// Eclipse - audition a drawing sheet against another drawing or a frozen take without changing an exposure.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/window/ElidedLabel.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"
#include "model/scene/DrawingObjects.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHash>
#include <QKeyEvent>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QSet>
#include <QSlider>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace {
constexpr int maxTakes = 4;
constexpr int maxBank = 192;

struct Slot {
    int layerId, frame, sheet;
    quint64 drawingId;
    bool operator==(Slot const&) const = default;
};

struct Artwork {
    Drawing drawing;
    QVector<Swatch> colours;
    QRectF bounds;
};

struct Take {
    Slot slot;
    quint64 serial;
    QString source;
    Artwork artwork;
};

class TakesButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && hasFocus() && isEnabled()) {
            auto* const key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
                key->accept();
                return true;
            }
        }
        return QToolButton::event(event);
    }
};

bool ordinaryLayer(Scene const& scene, Layer const& layer)
{
    return !scene.colourManaged && scene.controllers.isEmpty() && layer.kind == Layer::DrawingLayer
        && layer.id > 0 && layer.parent == 0 && layer.visible && !layer.locked && !layer.showsSymbol()
        && !layer.cloneGroup && !layer.syncGroup && !layer.bendOnBones && layer.bones.isEmpty()
        && layer.warp.isEmpty() && !layer.pointDeformer.any() && layer.constraint.kind == Constraint::None
        && layer.effects.isEmpty() && layer.paletteOverrides.isEmpty() && layer.morphs.isEmpty()
        && layer.links.isEmpty() && layer.colourSpace.isEmpty() && !layer.linesReshaped();
}

bool finite(double value, double limit)
{
    return std::isfinite(value) && std::abs(value) <= limit;
}

bool finitePoint(QPointF const& p)
{
    return finite(p.x(), 1e6) && finite(p.y(), 1e6);
}

bool ordinaryColour(QColor const& colour)
{
    return colour.isValid() && colour.spec() != QColor::ExtendedRgb;
}

std::optional<Artwork> copyArtwork(Scene const& scene, Layer const& layer, Drawing const& drawing, int sheet)
{
    if (layer.bitmapSheet(sheet) || !layer.sheetShown(sheet) || !drawing.pictures.isEmpty()
        || !drawing.model.isEmpty() || !drawing.rig.isEmpty())
        return {};
    auto const& strokes = drawing.strokesOf(sheet);
    auto const& fills = drawing.fillsOf(sheet);
    if (strokes.size() > 256 || fills.size() > 256 - strokes.size())
        return {};

    // The original stays untouched. Only resolved local flat bindings and ordinary bounded geometry
    // enter the isolated painter. Curve subdivision (up to 96+64 points per span) is budgeted too.
    QHash<int, Swatch const*> lookup;
    for (auto const& swatch : scene.palette) {
        if (lookup.contains(swatch.id))
            lookup[swatch.id] = nullptr;
        else
            lookup.insert(swatch.id, &swatch);
    }
    Artwork copy;
    QSet<int> used;
    auto const colour = [&](int id, QColor const& literal) {
        if (id == Scene::kNoSwatch)
            return ordinaryColour(literal);
        if (used.contains(id))
            return true;
        auto const* const swatch = lookup.value(id);
        if (id <= 0 || !swatch || swatch->palette < 0 || swatch->palette >= scene.paletteNames.size()
            || !scene.paletteLink(swatch->palette).isEmpty()
            || (scene.paletteOwner(swatch->palette) != 0 && scene.paletteOwner(swatch->palette) != layer.id)
            || swatch->kind != Swatch::Solid || swatch->isTexture() || swatch->cloneOf
            || !ordinaryColour(swatch->color) || used.size() >= 64)
            return false;
        used.insert(id);
        Swatch flat;
        flat.id = id;
        flat.color = swatch->color;
        copy.colours << flat;
        return true;
    };
    qsizetype budget = 120'000;
    for (auto const& stroke : strokes) {
        if (stroke.hidden)
            continue;
        if (stroke.points.size() > 2048 || stroke.thickness.size() > 64 || stroke.label.size() > 1024
            || stroke.texture || stroke.gradPlaced || !finite(stroke.width, 4096) || stroke.width < 0.0f
            || !colour(stroke.swatch, stroke.color))
            return {};
        budget -= stroke.points.size() * (stroke.curve ? 160 : stroke.thickness.isEmpty() ? 1 : 64)
            + stroke.points.size() * stroke.thickness.size();
        if (budget < 0)
            return {};
        for (auto const& p : stroke.points)
            if (!finitePoint(p.pos) || (p.handles && (!finitePoint(p.in) || !finitePoint(p.out)))
                || !finite(p.pressure, 8) || p.pressure < 0 || !finite(p.lean, 1) || p.opacity != 1)
                return {};
        for (auto const& t : stroke.thickness)
            if (!finite(t.at, 2048) || !finite(t.left, 8) || t.left < 0 || !finite(t.right, 8) || t.right < 0)
                return {};
        copy.drawing.strokesOf(sheet) << stroke;
    }
    for (auto const& fill : fills) {
        if (fill.hidden)
            continue;
        if (!fill.text.isEmpty() || fill.label.size() > 1024 || fill.follows || fill.texture || fill.gradPlaced
            || !fill.contours.isEmpty() || fill.outlines.size() > 128 || !colour(fill.swatch, fill.color))
            return {};
        for (auto const& outline : fill.outlines) {
            if (outline.size() > 2048 || (budget -= outline.size()) < 0
                || !std::all_of(outline.cbegin(), outline.cend(), finitePoint))
                return {};
        }
        copy.drawing.fillsOf(sheet) << fill;
    }
    copy.bounds = copy.drawing.bounds();
    return copy;
}

class TakesPreview final : public QWidget {
public:
    explicit TakesPreview(QWidget* owner) : QWidget(owner) { setMinimumHeight(92); }

    void setArt(std::optional<Artwork> current, std::optional<Artwork> alternate)
    {
        m_current = std::move(current);
        m_alternate = std::move(alternate);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        int const side = (width() - 8) / 2;
        if (side <= 16 || height() <= 16)
            return;

        QRectF bounds = m_current ? m_current->bounds : QRectF{};
        if (m_alternate && !m_alternate->bounds.isEmpty())
            bounds = bounds.isEmpty() ? m_alternate->bounds : bounds.united(m_alternate->bounds);
        double const fit = bounds.isEmpty() ? 1.0
            : std::min({8.0, (side - 16.0) / bounds.width(), (height() - 16.0) / bounds.height()});
        auto const draw = [&](int left, std::optional<Artwork> const& art) {
            QRect const area(left, 0, side, height());
            painter.save();
            painter.setClipRect(area);
            constexpr int tile = 10;
            for (int y = 0; y < height(); y += tile)
                for (int x = 0; x < side; x += tile)
                    painter.fillRect(left + x, y, tile, tile, ((x / tile + y / tile) & 1) ? QColor(189, 190, 193) : QColor(230, 231, 234));
            if (art && !art->bounds.isEmpty()) {
                Scene palette;
                palette.palette = art->colours;
                painter.setRenderHint(QPainter::Antialiasing);
                painter.translate(QRectF(area).center());
                painter.scale(fit, fit);
                painter.translate(-bounds.center());
                Canvas::paintDrawing(painter, palette, art->drawing, 1.0);
            }
            painter.restore();
        };
        draw(0, m_current);
        draw(width() - side, m_alternate);
    }

private:
    std::optional<Artwork> m_current, m_alternate;
};

QLabel* words(QWidget& owner, QString const& value = {})
{
    auto* const label = new QLabel(value, &owner);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString numberedArtwork(int bank, Drawing const& drawing)
{
    QString const literal = drawing.name.left(120).simplified();
    return literal.isEmpty() ? MainWindow::tr("Bank #%1").arg(bank + 1)
                             : MainWindow::tr("Bank #%1: %2").arg(bank + 1).arg(literal);
}

QString drawingDetails(Artwork const& art, int sheet)
{
    QStringList ids;
    for (auto const& swatch : art.colours)
        ids << QStringLiteral("#%1 %2").arg(swatch.id).arg(swatch.color.name(QColor::HexArgb).toUpper());
    return MainWindow::tr("%1 lines, %2 fills. Local bindings (alpha, red, green, blue): %3. Unbound colours are shown as authored.")
        .arg(art.drawing.strokesOf(sheet).size()).arg(art.drawing.fillsOf(sheet).size())
        .arg(ids.isEmpty() ? MainWindow::tr("none") : ids.join(QStringLiteral(", ")));
}
} // namespace

struct WindowDrawingTakes {
    QVector<Take> entries;
    quint64 next = 1;
};

void MainWindow::addDrawingTakes(ViewTitleBar& bar)
{
    auto* const button = new TakesButton(&bar);
    auto const title = tr("Drawing Takes");
    button->setObjectName(QStringLiteral("DrawingTakes"));
    button->setProperty("viewUtility", true);
    button->setText(tr("Takes"));
    button->setToolTip(title);
    button->setAccessibleName(title);
    button->setAccessibleDescription(tr("Compare drawing artwork without changing which drawing is exposed."));
    button->setAutoRaise(true);
    button->setFixedHeight(20);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    // The useful pointer path must not take focus from a pending entry before it can be checked.
    button->setFocusPolicy(Qt::TabFocus);
    bar.setDockUtility(button);
    connect(button, &QToolButton::clicked, this, [this, button] { showDrawingTakes(*button); });
}

void MainWindow::showDrawingTakes(QToolButton& button)
{
    if (m_reviewingDrawingTakes || QApplication::activeModalWidget())
        return;
    auto const report = [this, &button](QString const& text) {
        statusBar()->showMessage(text, 7000);
        if (button.isVisible() && button.window() != this)
            QToolTip::showText(button.mapToGlobal(QPoint(0, button.height())), text, &button);
    };
    auto const blocked = [this]() -> QString {
        if (m_playTimer.isActive() || m_shuttleTimer.isActive() || m_mini || (m_shuttle && m_shuttle->isSliderDown()))
            return tr("Pause playback or stop shuttling before opening Drawing Takes.");
        if (m_dbReadOnly || !m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            return tr("Drawing Takes needs an editable standalone Animation scene.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing. Return finishes it; Escape cancels it.");
        if (m_timeline->hasPendingEntry() || (m_xsheet && m_xsheet->hasPendingEntry()))
            return tr("Finish or cancel the active Timeline or Xsheet entry before opening Drawing Takes.");
        if ((m_canvas && m_canvas->planeInputActive()) || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before opening Drawing Takes.");
        return {};
    };
    if (auto const issue = blocked(); !issue.isEmpty()) {
        report(issue);
        return;
    }

    auto const& scene = m_document->scene();
    int const row = layer(), selectedFrame = frame();
    if (scene.layers.size() > 2048 || scene.palette.size() > 8192 || row < 0 || row >= scene.layers.size()) {
        report(tr("Select an ordinary drawing exposure in a supported scene."));
        return;
    }
    auto const& owner = scene.layers.at(row);
    int const bank = owner.drawingAt(selectedFrame);
    if (!ordinaryLayer(scene, owner) || owner.drawings.size() > maxBank || owner.cells.size() > 250'000
        || bank < 0 || bank >= owner.drawings.size() || scene.layerIndex(owner.id) != row
        || std::count_if(scene.layers.cbegin(), scene.layers.cend(), [&](Layer const& item) { return item.id == owner.id; }) != 1) {
        report(tr("Select an exposure on a visible, unlocked, standalone vector drawing layer with no rig, effects or palette overrides."));
        return;
    }
    QSet<quint64> identities;
    for (auto const& item : owner.drawings) {
        if (!item.editIdentity || identities.contains(item.editIdentity)) {
            report(tr("This drawing bank does not have distinct drawing identities."));
            return;
        }
        identities.insert(item.editIdentity);
    }

    if (!m_drawingTakes) {
        m_drawingTakes = std::make_shared<WindowDrawingTakes>();
        auto const clear = [state = m_drawingTakes] { state->entries.clear(); };
        connect(m_document, &Document::resetDone, this, clear);
        connect(m_document, &Document::levelChanged, this, clear);
    }
    auto& state = *m_drawingTakes;
    auto const currentId = owner.drawings.at(bank).editIdentity;
    auto* const document = m_document;
    auto const sourcePath = m_path;
    QScopedValueRollback<bool> const reviewing(m_reviewingDrawingTakes, true);

    QDialog dialog(button.window());
    dialog.setWindowTitle(tr("Drawing Takes"));
    dialog.setObjectName(QStringLiteral("DrawingTakesDialog"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const what = new ElidedLabel(&dialog);
    what->setObjectName(QStringLiteral("DrawingTakesOwner"));
    what->setTextFormat(Qt::PlainText);
    what->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const prefix = tr("Frame %1 · Layer #%2").arg(selectedFrame + 1).arg(owner.id);
    QString const full = tr("%1: %2 · %3").arg(prefix, owner.name.left(120).simplified(), numberedArtwork(bank, owner.drawings.at(bank)));
    what->setFullText(full, QStringLiteral("<span>%1</span>").arg(full.toHtmlEscaped()), prefix);
    layout->addWidget(what);
    layout->addWidget(words(dialog, tr("One sheet, at the same scale and position on both sides. This is not the Camera view. Takes stay only in this open scene session.")));

    auto* const fields = new QFormLayout;
    fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto* const sheet = new QComboBox(&dialog);
    sheet->setObjectName(QStringLiteral("DrawingTakesSheet"));
    sheet->setAccessibleName(tr("Art sheet"));
    sheet->addItems({tr("Underlay Art"), tr("Colour Art"), tr("Line Art"), tr("Overlay Art")});
    sheet->setCurrentIndex(m_canvas ? Canvas::sheetOf(m_canvas->art()) : int(Drawing::LineSheet));
    fields->addRow(tr("&Art sheet:"), sheet);
    auto* const alternate = new QComboBox(&dialog);
    alternate->setObjectName(QStringLiteral("DrawingTakesAlternate"));
    alternate->setAccessibleName(tr("Compare with"));
    alternate->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    alternate->setMinimumContentsLength(14);
    alternate->setMaxVisibleItems(12);
    fields->addRow(tr("Compare &with:"), alternate);
    layout->addLayout(fields);

    auto* const labels = new QHBoxLayout;
    auto* const left = words(dialog, tr("Current exposure"));
    auto* const right = words(dialog, tr("Alternate"));
    left->setObjectName(QStringLiteral("DrawingTakesCurrent"));
    right->setObjectName(QStringLiteral("DrawingTakesTarget"));
    labels->addWidget(left, 1);
    labels->addWidget(right, 1);
    layout->addLayout(labels);
    auto* const preview = new TakesPreview(&dialog);
    preview->setObjectName(QStringLiteral("DrawingTakesPreview"));
    preview->setAccessibleName(tr("Side-by-side artwork on a transparency checkerboard"));
    layout->addWidget(preview, 1);
    auto* const status = words(dialog);
    status->setObjectName(QStringLiteral("DrawingTakesStatus"));
    layout->addWidget(status);

    auto* const box = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const keep = box->addButton(tr("&Keep Take"), QDialogButtonBox::ActionRole);
    auto* const remove = box->addButton(tr("&Remove Take"), QDialogButtonBox::ActionRole);
    keep->setObjectName(QStringLiteral("DrawingTakesKeep"));
    remove->setObjectName(QStringLiteral("DrawingTakesRemove"));
    keep->setAccessibleDescription(tr("Freeze the right preview without modifying the drawing."));
    remove->setAccessibleDescription(tr("Forget the selected session take without modifying the drawing."));
    for (auto* control : {keep, remove, box->button(QDialogButtonBox::Close)})
        control->setAutoDefault(false);
    connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(box);

    QSet<int> exposed;
    for (int const cell : owner.cells)
        exposed.insert(cell);
    int const liveCount = int(owner.drawings.size());
    bool invalidated = false;
    auto const slot = [&] { return Slot{owner.id, selectedFrame, sheet->currentIndex(), currentId}; };
    auto const stillCurrent = [&] {
        return !invalidated && m_document == document && m_path == sourcePath && frame() == selectedFrame && layer() == row
            && blocked().isEmpty();
    };
    auto const orderedChoices = [&](int preferred) {
        QSignalBlocker const blockSignals(alternate);
        alternate->clear();
        for (int i = 0; i < liveCount; ++i) {
            QString text = numberedArtwork(i, owner.drawings.at(i));
            if (i == bank)
                text += tr(" (current)");
            else if (!exposed.contains(i))
                text += tr(" (unexposed)");
            alternate->addItem(text);
        }
        for (auto const& take : std::as_const(state.entries))
            alternate->addItem(take.slot == slot() ? tr("Take #%1 · %2").arg(take.serial).arg(take.source)
                                                   : tr("Take #%1 (another frame, drawing or sheet)").arg(take.serial));
        alternate->setCurrentIndex(preferred);
    };
    auto const caption = [](QLabel& label, QString const& name, QString const& description) {
        label.setText(name);
        label.setToolTip(description.isEmpty() ? QString() : QStringLiteral("<span>%1</span>").arg(description.toHtmlEscaped()));
        label.setAccessibleDescription(description);
    };
    std::optional<Artwork> rightArt;
    auto const update = [&] {
        if (!stillCurrent()) {
            dialog.reject();
            return;
        }
        int const index = alternate->currentIndex();
        int const chosenSheet = sheet->currentIndex();
        bool const live = index >= 0 && index < liveCount;
        int const stored = index - liveCount;
        bool const saved = stored >= 0 && stored < state.entries.size();
        auto current = copyArtwork(scene, owner, owner.drawings.at(bank), chosenSheet);
        rightArt.reset();
        if (current && live)
            rightArt = index == bank ? current : copyArtwork(scene, owner, owner.drawings.at(index), chosenSheet);
        else if (current && saved && state.entries.at(stored).slot == slot())
            rightArt = state.entries.at(stored).artwork;
        keep->setEnabled(live && rightArt && !rightArt->bounds.isEmpty() && state.entries.size() < maxTakes);
        remove->setEnabled(saved);
        caption(*left, tr("Current exposure"), current ? drawingDetails(*current, chosenSheet) : QString());
        caption(*right, saved ? tr("Frozen take") : tr("Drawing bank"), rightArt ? drawingDetails(*rightArt, chosenSheet) : QString());
        preview->setArt(std::move(current), rightArt);
        if (!rightArt)
            status->setText(saved && state.entries.at(stored).slot != slot()
                ? tr("This take belongs to a different frame, drawing or sheet. Return to that slot to view it.")
                : tr("Preview unavailable. Use a visible vector sheet with supported flat strokes and fills, local solid colours and no linked pictures, text or textures."));
        else if (state.entries.size() >= maxTakes && live)
            status->setText(tr("Four takes are kept. Remove a take to make room."));
        else if (rightArt->bounds.isEmpty())
            status->setText(tr("The alternate sheet has no visible artwork."));
        else if (saved)
            status->setText(tr("A frozen take keeps its original artwork and colours, even if you edit the current drawing."));
        else
            status->setText(tr("Keep Take freezes the right preview. No art or exposure is changed."));
    };

    connect(alternate, &QComboBox::currentIndexChanged, &dialog, update);
    connect(sheet, &QComboBox::currentIndexChanged, &dialog, [&] { orderedChoices(alternate->currentIndex()); update(); });
    connect(keep, &QPushButton::clicked, &dialog, [&] {
        if (!stillCurrent() || !keep->isEnabled() || !rightArt)
            return;
        int const index = alternate->currentIndex();
        state.entries.push_back({slot(), state.next++, numberedArtwork(index, owner.drawings.at(index)), *rightArt});
        orderedChoices(liveCount + int(state.entries.size()) - 1);
        update();
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        int const stored = alternate->currentIndex() - liveCount;
        if (!stillCurrent() || stored < 0 || stored >= state.entries.size())
            return;
        state.entries.removeAt(stored);
        orderedChoices(bank);
        update();
    });

    // The lease lasts only while the document and the exact native cell are unchanged. Edits
    // made after Close may change the live preview without modifying an already frozen take.
    auto const invalidate = [&] {
        invalidated = true;
        dialog.reject();
    };
    connect(document, &Document::changed, &dialog, invalidate);
    connect(document, &Document::resetDone, &dialog, invalidate);
    connect(document, &Document::levelChanged, &dialog, invalidate);
    connect(m_timeline, &Timeline::currentCellChanged, &dialog, invalidate);
    orderedChoices(bank);
    update();
    alternate->setFocus();
    QRect const work = button.screen()->availableGeometry();
    dialog.resize(QSize(660, 414).boundedTo(work.size() - QSize(24, 32)));
    dialog.move(work.center() - QPoint(dialog.width() / 2, dialog.height() / 2));
    dialog.exec();
}
