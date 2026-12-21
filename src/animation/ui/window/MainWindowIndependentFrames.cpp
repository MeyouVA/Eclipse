// Eclipse - make each selected frame of a hold independently editable.
#include "animation/ui/window/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSet>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/ElidedLabel.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

namespace {

constexpr int frameLimit = 24;
constexpr qint64 copyBudget = 1000000;

bool originalUsedElsewhere(Layer const& layer, int drawing, int first, int last)
{
    // Pinned originals also belong to the drawing bank even if the exposure is fully selected.
    return layer.drawings[drawing].pinned
        || std::find(layer.cells.cbegin(), layer.cells.cbegin() + first, drawing) != layer.cells.cbegin() + first
        || std::find(layer.cells.cbegin() + last + 1, layer.cells.cend(), drawing) != layer.cells.cend();
}

bool exceedsCopyBudget(Drawing const& original, int count)
{
    qint64 entries = original.pictures.size();
    qint64 const limit = copyBudget / count;
    for (int art = 0; art < Drawing::SheetCount; ++art) {
        for (Stroke const& stroke : original.strokesOf(art)) {
            entries += 1 + stroke.points.size();
            if (entries > limit)
                return true;
        }
        for (Fill const& fill : original.fillsOf(art)) {
            ++entries;
            for (Stroke const& contour : fill.contours)
                entries += 1 + contour.points.size();
            for (QPolygonF const& outline : fill.outlines)
                entries += 1 + outline.size();
            if (entries > limit)
                return true;
        }
    }
    return entries > limit;
}

struct HeldFrames {
    int layerId = 0;
    int drawing = Layer::kNoDrawing;
    quint64 identity = 0;
    int firstCopy = -1;
    QString error;
};

HeldFrames inspect(Scene const& scene, int layer, int first, int last)
{
    auto const refuse = [](QString const& error) { return HeldFrames{0, Layer::kNoDrawing, 0, -1, error}; };
    if (layer < 0 || layer >= scene.layers.size() || first < 0 || first > last || last >= scene.frameCount())
        return refuse(MainWindow::tr("Select drawing frames on one layer in the Timeline."));
    if (last - first + 1 > frameLimit)
        return refuse(MainWindow::tr("Select at most %1 frames to make independent at a time.").arg(frameLimit));
    auto const& track = scene.layers[layer];
    if (track.kind != Layer::DrawingLayer || track.showsSymbol() || track.cloneGroup || track.syncGroup)
        return refuse(MainWindow::tr("Choose an ordinary drawing layer without shared drawings or synced timing."));
    if (track.locked || !scene.shows(layer))
        return refuse(MainWindow::tr("Choose a visible, unlocked drawing layer."));
    if (last >= track.cells.size())
        return refuse(MainWindow::tr("Choose an existing held drawing."));
    int const drawing = track.drawingAt(first);
    if (drawing < 0 || drawing >= track.drawings.size()
        || std::any_of(track.cells.cbegin() + first, track.cells.cbegin() + last + 1, [drawing](int d) { return d != drawing; }))
        return refuse(MainWindow::tr("Select frames within one held drawing, without gaps or different drawings."));
    // A new boundary must not replace an authored key exposure, even with an implicit key at that frame.
    if (std::any_of(track.keyExposures.cbegin(), track.keyExposures.cend(), [first, last](int key) { return first <= key && key <= last + 1; }))
        return refuse(MainWindow::tr("Choose frames clear of an existing key exposure at either edge or inside the selection."));
    if (!track.morphs.isEmpty())
        return refuse(MainWindow::tr("This layer uses morphing. Choose a layer without morphs."));
    for (Keyframe const& key : track.keys)
        for (PointMove const& move : key.pose.points)
            if (move.drawing == drawing)
                return refuse(MainWindow::tr("This drawing has animated points. It cannot be separated without changing that animation."));
    auto const& original = track.drawings[drawing];
    if (!original.model.isEmpty()
        || std::any_of(original.pictures.cbegin(), original.pictures.cend(), [](Picture const& p) { return p.linked; }))
        return refuse(MainWindow::tr("Choose a drawing without linked images or a 3D model."));
    int const start = originalUsedElsewhere(track, drawing, first, last) ? first : first + 1;
    if (start > last)
        return refuse(MainWindow::tr("This frame already has a drawing of its own."));
    if (exceedsCopyBudget(original, last - start + 1))
        return refuse(MainWindow::tr("Select fewer frames. This artwork is too dense to copy that many times at once."));
    return {track.id, drawing, original.editIdentity, start, {}};
}

void duplicateFrames(Layer& layer, HeldFrames const& target, int last)
{
    Drawing const original = std::as_const(layer.drawings)[target.drawing];
    QSet<QString> names;
    for (int i = 0; i < layer.drawings.size(); ++i)
        if (std::as_const(layer.drawings)[i].set == original.set)
            names.insert(layer.drawingLabel(i));

    for (int frame = target.firstCopy; frame <= last; ++frame) {
        Drawing copy = original;
        QString const base = MainWindow::tr("Frame %1").arg(frame + 1);
        copy.name = base;
        for (int n = 2; names.contains(copy.name); ++n)
            copy.name = MainWindow::tr("%1 (%2)").arg(base).arg(n);
        names.insert(copy.name);
        copy.pinned = false;
        copy.editIdentity = nextDrawingIdentity();
        copy.renewPointIdentities();
        layer.cells[frame] = int(layer.drawings.size());
        layer.drawings.push_back(std::move(copy));
    }
}

}  // namespace

void MainWindow::onActionMakeHeldFramesIndependent()
{
    auto const notice = [this](QString const& message) { statusBar()->showMessage(message, 6000); };
    auto const available = [&]() -> bool {
        QString reason;
        if (m_playTimer.isActive())
            reason = tr("Pause playback before making held frames independent.");
        else if (m_dbReadOnly)
            reason = tr("This scene is open to look at. Its drawings were not changed.");
        else if (!m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            reason = tr("Use Make Held Frames Independent in a standalone Animation scene.");
        else if (hasSceneTextEditor())
            reason = tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it.");
        else if (m_canvas->planeInputActive() || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            reason = tr("Finish or cancel the drawing gesture before making these frames independent.");
        if (reason.isEmpty())
            return true;
        notice(reason);
        return false;
    };
    if (!available())
        return;
    auto const layers = m_timeline->selectedLayers();
    int const first = m_timeline->selectionFirstFrame(), last = m_timeline->selectionLastFrame();
    if (layers.size() != 1 || !m_timeline->isVisible() || m_timeline->visibleRegion().isEmpty()
        || (first != last && !m_timeline->hasContiguousDrawingCellSpan())) {
        notice(tr("Select drawing frames on one visible layer in the Timeline."));
        return;
    }
    int const layer = layers.front();
    HeldFrames const target = inspect(m_document->scene(), layer, first, last);
    if (!target.error.isEmpty()) {
        notice(target.error);
        return;
    }

    auto* const document = m_document;
    QString const path = m_path;
    QDialog dialog(m_timeline->window());
    dialog.setObjectName(QStringLiteral("IndependentHeldFramesDialog"));
    QString const title = tr("Make Held Frames Independent");
    dialog.setWindowTitle(title);
    auto* const layout = new QVBoxLayout(&dialog);
    auto const* const track = &document->scene().layers[layer];
    auto* const name = new ElidedLabel(&dialog);
    name->setObjectName(QStringLiteral("IndependentHeldFramesSource"));
    name->setTextFormat(Qt::PlainText);
    name->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const source = tr("Layer %1: %2. Drawing: %3.").arg(layer + 1).arg(track->name, track->drawingLabel(target.drawing));
    name->setFullText(source, QStringLiteral("<span>%1</span>").arg(source.toHtmlEscaped()));
    layout->addWidget(name);
    QLocale const locale;
    auto* const scope = new QLabel(first == last ? tr("Frame %1").arg(locale.toString(first + 1))
        : tr("Frames %1 to %2").arg(locale.toString(first + 1), locale.toString(last + 1)), &dialog);
    scope->setObjectName(QStringLiteral("IndependentHeldFramesRange"));
    scope->setTextFormat(Qt::PlainText);
    layout->addWidget(scope);
    auto* const help = new QLabel(tr("Each selected Timeline frame will have its own editable drawing. The other cells, layer keys, effects and palette stay the same."), &dialog);
    help->setTextFormat(Qt::PlainText);
    help->setWordWrap(true);
    layout->addWidget(help);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const make = buttons->addButton(tr("Make Independent"), QDialogButtonBox::AcceptRole);
    make->setObjectName(QStringLiteral("IndependentHeldFramesApply"));
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setFocus();
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    bool stale = false;
    auto const invalidate = [&] {
        stale = true;
        make->setEnabled(false);
        help->setText(tr("The selected frames or scene changed. Close this dialog and select the frames again."));
    };
    connect(document, &Document::changed, &dialog, invalidate);
    connect(m_timeline, &Timeline::selectionChanged, &dialog, invalidate);
    connect(m_timeline, &Timeline::currentCellChanged, &dialog, invalidate);
    dialog.resize(410, dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || m_document != document || path != m_path || m_timeline->selectedLayers() != layers
        || m_timeline->selectionFirstFrame() != first || m_timeline->selectionLastFrame() != last) {
        notice(tr("The selected frames or scene changed. Select the intended frames and try again."));
        return;
    }
    if (!available())
        return;
    HeldFrames const checked = inspect(document->scene(), layer, first, last);
    if (!checked.error.isEmpty()) {
        notice(checked.error);
        return;
    }
    if (checked.layerId != target.layerId || checked.identity != target.identity || checked.firstCopy != target.firstCopy) {
        notice(tr("The selected drawing changed. Select the intended frames and try again."));
        return;
    }

    document->editScene(title, [=](Scene& scene) { duplicateFrames(scene.layers[layer], checked, last); });
    notice(first == last ? tr("This frame now has its own editable drawing.") : tr("The selected frames now have independent drawings."));
}
