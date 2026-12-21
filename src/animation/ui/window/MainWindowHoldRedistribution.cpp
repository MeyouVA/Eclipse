// Eclipse - rebalance existing drawing holds without shifting any frames or copying drawings.
#include "animation/ui/window/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>

#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/ElidedLabel.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

namespace {

constexpr int frameLimit = 240;
constexpr int runLimit = 16;

struct Run {
    int drawing = Layer::kNoDrawing, frames = 0;
    quint64 identity = 0;
    bool operator==(Run const&) const = default;
};

struct HoldTiming {
    int layerId = 0;
    QVector<Run> runs;
    QString error;
};

HoldTiming inspectTiming(Scene const& scene, int index, int first, int last)
{
    auto const deny = [](QString const& reason) { return HoldTiming{0, {}, reason}; };
    if (index < 0 || index >= scene.layers.size() || first < 0 || first >= last || last >= scene.frameCount())
        return deny(MainWindow::tr("Select complete drawing holds on one Timeline layer."));
    if (last - first + 1 > frameLimit)
        return deny(MainWindow::tr("Select no more than %1 frames at once.").arg(frameLimit));
    auto const& layer = scene.layers[index];
    if (layer.kind != Layer::DrawingLayer || layer.showsSymbol() || layer.cloneGroup || layer.syncGroup)
        return deny(MainWindow::tr("Choose one drawing layer without shared drawings or synced timing."));
    if (!scene.shows(index))
        return deny(MainWindow::tr("Choose a visible, unlocked drawing layer."));
    for (int ancestor = index, depth = 0; ancestor >= 0; ancestor = scene.parentIndex(ancestor))
        if (++depth > 256 || scene.layers[ancestor].locked)
            return deny(MainWindow::tr("Choose a drawing layer with no locks on it or its parent layers."));
    if (last >= layer.cells.size())
        return deny(MainWindow::tr("Choose a range entirely within existing drawing holds."));
    if (!layer.morphs.isEmpty())
        return deny(MainWindow::tr("Choose a drawing layer without morphs."));
    if (std::any_of(layer.keyExposures.cbegin(), layer.keyExposures.cend(), [first, last](int k) { return first <= k && k <= last; }))
        return deny(MainWindow::tr("The selection contains an explicit key exposure. Choose a range without them."));
    for (int f = first; f <= last; ++f) {
        int const drawing = layer.drawingAt(f);
        if (drawing < 0 || drawing >= layer.drawings.size())
            return deny(MainWindow::tr("Choose complete drawing holds without empty cells."));
    }
    if (layer.drawingAt(first - 1) == layer.drawingAt(first) || layer.drawingAt(last + 1) == layer.drawingAt(last))
        return deny(MainWindow::tr("Include the entire first and last holds, not just their middle frames."));

    HoldTiming result{layer.id, {}, {}};
    QSet<int> drawings;
    for (int f = first; f <= last; ++f) {
        int const indexInBank = layer.drawingAt(f);
        if (!result.runs.isEmpty() && result.runs.back().drawing == indexInBank) {
            ++result.runs.back().frames;
            continue;
        }
        if (result.runs.size() >= runLimit)
            return deny(MainWindow::tr("Select no more than %1 drawing holds at once.").arg(runLimit));
        auto const& drawing = layer.drawings[indexInBank];
        if (!drawings.contains(indexInBank)) {
            if (!drawing.model.isEmpty()
                || std::any_of(drawing.pictures.cbegin(), drawing.pictures.cend(), [](Picture const& picture) { return picture.linked; }))
                return deny(MainWindow::tr("Choose drawings without linked images or 3D models."));
            drawings.insert(indexInBank);
        }
        result.runs.append({indexInBank, 1, drawing.editIdentity});
    }
    if (result.runs.size() < 2)
        return deny(MainWindow::tr("Select at least two complete drawing holds."));
    for (Keyframe const& key : layer.keys)
        for (PointMove const& move : key.pose.points)
            if (drawings.contains(move.drawing))
                return deny(MainWindow::tr("A selected drawing has animated points. Its timing was not changed."));
    return result;
}

void literal(ElidedLabel& label, QString const& text)
{
    label.setTextFormat(Qt::PlainText);
    label.setWidthMode(ElidedLabel::WidthMode::Readout);
    label.setFullText(text, QStringLiteral("<span>%1</span>").arg(text.toHtmlEscaped()));
}

QLabel* plainLabel(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    return label;
}

}  // namespace

void MainWindow::onActionRedistributeExposureHolds()
{
    QString const title = tr("Redistribute Exposure Holds");
    auto const notice = [this](QString const& message) { statusBar()->showMessage(message, 6000); };
    auto const available = [&]() -> bool {
        QString reason;
        if (m_playTimer.isActive())
            reason = tr("Pause playback before changing exposure holds.");
        else if (m_dbReadOnly)
            reason = tr("This scene is open to look at. Its exposure holds were not changed.");
        else if (!m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            reason = tr("Redistribute holds in a standalone Animation scene.");
        else if (hasSceneTextEditor())
            reason = tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it.");
        else if (m_canvas->planeInputActive() || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            reason = tr("Finish or cancel the drawing gesture before changing these exposure holds.");
        if (reason.isEmpty())
            return true;
        notice(reason);
        return false;
    };
    auto const activeGrid = [this] {
        return m_timeline->isVisible() && !m_timeline->visibleRegion().isEmpty() && m_timeline->hasContiguousDrawingCellSpan();
    };
    if (!available())
        return;
    QVector<int> const layers = m_timeline->selectedLayers();
    if (layers.size() != 1 || !activeGrid()) {
        notice(tr("Select two or more complete drawing holds on one visible layer in the Timeline."));
        return;
    }
    int const index = layers.front();
    int const first = m_timeline->selectionFirstFrame(), last = m_timeline->selectionLastFrame();
    auto* const document = m_document;
    QString const path = m_path;
    HoldTiming const before = inspectTiming(document->scene(), index, first, last);
    if (!before.error.isEmpty()) {
        notice(before.error);
        return;
    }

    QDialog dialog(m_timeline->window());
    dialog.setObjectName(QStringLiteral("RedistributeHoldsDialog"));
    dialog.setWindowTitle(title);
    auto* const layout = new QVBoxLayout(&dialog);
    QLocale const locale;
    auto const span = [&](int start, int frames) {
        return frames == 1 ? locale.toString(start + 1)
            : tr("%1 to %2").arg(locale.toString(start + 1), locale.toString(start + frames));
    };
    int const total = last - first + 1;
    auto const& layer = document->scene().layers[index];
    auto* const source = new ElidedLabel(&dialog);
    source->setObjectName(QStringLiteral("RedistributeHoldsSource"));
    literal(*source, tr("Layer %1: %2. Frames %3.").arg(QString::number(index + 1), layer.name, span(first, total)));
    layout->addWidget(source);
    auto* const help = plainLabel(tr("Change how long each existing drawing is held. Keep the same total to apply. The drawing order, frames outside the selection, and existing keys stay in place."), &dialog);
    help->setWordWrap(true);
    layout->addWidget(help);

    auto* const scroll = new QScrollArea(&dialog);
    scroll->setObjectName(QStringLiteral("RedistributeHoldsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* const list = new QWidget(scroll);
    auto* const grid = new QGridLayout(list);
    grid->setColumnStretch(0, 1);
    grid->setContentsMargins(0, 3, 6, 3);
    grid->setVerticalSpacing(4);
    grid->addWidget(plainLabel(tr("Drawing"), list), 0, 0);
    grid->addWidget(plainLabel(tr("Current frames"), list), 0, 1);
    grid->addWidget(plainLabel(tr("New hold"), list), 0, 2);
    grid->addWidget(plainLabel(tr("Proposed frames"), list), 0, 3);
    QVector<QSpinBox*> edits;
    QVector<QLabel*> proposed;
    int originalStart = first;
    int const n = int(before.runs.size());
    for (int i = 0; i < n; ++i) {
        auto const& run = before.runs[i];
        auto* const drawing = new ElidedLabel(list);
        drawing->setObjectName(QStringLiteral("RedistributeHoldsDrawing"));
        QString const label = tr("Drawing %1: %2").arg(QString::number(run.drawing + 1), layer.drawingLabel(run.drawing));
        literal(*drawing, label);
        auto* const current = plainLabel(span(originalStart, run.frames), list);
        current->setObjectName(QStringLiteral("RedistributeHoldsCurrent"));
        auto* const value = new QSpinBox(list);
        value->setObjectName(QStringLiteral("RedistributeHoldFrames"));
        value->setAccessibleName(tr("Hold %1, %2: frames").arg(QString::number(i + 1), label));
        value->setRange(1, total - n + 1);
        value->setValue(run.frames);
        auto* const preview = plainLabel({}, list);
        preview->setObjectName(QStringLiteral("RedistributeHoldsProposed"));
        grid->addWidget(drawing, i + 1, 0);
        grid->addWidget(current, i + 1, 1);
        grid->addWidget(value, i + 1, 2);
        grid->addWidget(preview, i + 1, 3);
        edits.append(value);
        proposed.append(preview);
        originalStart += run.frames;
    }
    grid->setRowStretch(n + 1, 1);
    scroll->setWidget(list);
    layout->addWidget(scroll, 1);

    auto* const feedback = new QHBoxLayout;
    auto* const even = new QPushButton(tr("Even Out Holds"), &dialog);
    even->setObjectName(QStringLiteral("RedistributeHoldsEven"));
    even->setAutoDefault(false);
    feedback->addWidget(even, 0);
    auto* const summary = plainLabel({}, &dialog);
    summary->setObjectName(QStringLiteral("RedistributeHoldsTotal"));
    summary->setWordWrap(true);
    feedback->addWidget(summary, 1);
    layout->addLayout(feedback);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Timing"), QDialogButtonBox::AcceptRole);
    apply->setObjectName(QStringLiteral("RedistributeHoldsApply"));
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool stale = false;
    QString const staleMessage = tr("The selected cells or scene changed. Close this dialog and select the frames again.");
    auto const refresh = [&] {
        if (stale) {
            apply->setEnabled(false);
            even->setEnabled(false);
            summary->setText(staleMessage);
            return;
        }
        int used = 0;
        bool changed = false;
        for (int i = 0; i < n; ++i) {
            int const size = edits[i]->value();
            proposed[i]->setText(used + size <= total ? span(first + used, size) : tr("Over range"));
            used += size;
            changed |= size != before.runs[i].frames;
        }
        int const left = total - used;
        if (left > 0)
            summary->setText(tr("%1 frame(s) left to assign.").arg(locale.toString(left)));
        else if (left < 0)
            summary->setText(tr("%1 frame(s) over the selection length.").arg(locale.toString(-left)));
        else
            summary->setText(changed ? tr("Total: %1 frames. Ready to apply.").arg(locale.toString(total))
                                     : tr("Total: %1 frames. No timing changes.").arg(locale.toString(total)));
        apply->setEnabled(left == 0 && changed);
    };
    for (auto* const value : edits)
        connect(value, &QSpinBox::valueChanged, &dialog, refresh);
    connect(even, &QPushButton::clicked, &dialog, [&] {
        for (int i = 0; i < n; ++i) {
            QSignalBlocker const hold(edits[i]);
            edits[i]->setValue(total / n + (i < total % n ? 1 : 0));
        }
        refresh();
    });
    auto const invalidate = [&] { stale = true; refresh(); };
    connect(document, &Document::changed, &dialog, invalidate);
    connect(m_timeline, &Timeline::selectionChanged, &dialog, invalidate);
    connect(m_timeline, &Timeline::currentCellChanged, &dialog, invalidate);
    refresh();
    auto const area = dialog.parentWidget()->screen()->availableGeometry().size();
    dialog.resize(QSize(550, std::min(470, 219 + n * 30)).boundedTo(area - QSize(24, 32)));
    edits.front()->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || document != m_document || path != m_path || !activeGrid() || layers != m_timeline->selectedLayers()
        || first != m_timeline->selectionFirstFrame() || last != m_timeline->selectionLastFrame()) {
        notice(staleMessage);
        return;
    }
    if (!available())
        return;
    HoldTiming const after = inspectTiming(document->scene(), index, first, last);
    if (!after.error.isEmpty()) {
        notice(after.error);
        return;
    }
    if (after.layerId != before.layerId || after.runs != before.runs) {
        notice(staleMessage);
        return;
    }

    QVector<int> newCells;
    newCells.reserve(total);
    bool changed = false;
    for (int i = 0; i < n; ++i) {
        int const size = edits[i]->value();
        if (size < 1 || size > total - newCells.size())
            return;
        for (int f = 0; f < size; ++f)
            newCells.append(after.runs[i].drawing);
        changed |= size != after.runs[i].frames;
    }
    if (!changed || newCells.size() != total)
        return;
    document->editScene(title, [&](Scene& scene) {
        auto& cells = scene.layers[index].cells;
        std::copy(newCells.cbegin(), newCells.cend(), cells.begin() + first);
    });
    notice(tr("Exposure timing updated. The selection length and drawing order stayed the same."));
}
