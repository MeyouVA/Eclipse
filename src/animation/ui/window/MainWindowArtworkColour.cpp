// Eclipse - preview a swatch replacement on the exact selected vector artwork.
#include "animation/ui/window/MainWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QIcon>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>

#include "animation/ui/window/ElidedLabel.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

namespace {

QLabel* plain(QString const& text, QWidget* owner)
{
    auto* const label = new QLabel(text, owner);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QString tooltip(QString const& label)
{
    return QStringLiteral("<span>%1</span>").arg(label.toHtmlEscaped());
}

QIcon chip(QColor const& colour)
{
    QPixmap patch(23, 15);
    QPainter painter(&patch);
    painter.fillRect(patch.rect(), QColor(224, 224, 224));
    for (int y = 0; y < patch.height(); y += 5)
        for (int x = 0; x < patch.width(); x += 5)
            if ((x / 5 + y / 5) % 2)
                painter.fillRect(QRect(x, y, 5, 5).intersected(patch.rect()), QColor(135, 135, 135));
    painter.fillRect(patch.rect(), colour);
    painter.end();
    return QIcon(patch);
}

} // namespace

void MainWindow::onActionReplaceSelectedArtworkColour()
{
    if (QApplication::activeModalWidget())
        return;
    auto const notice = [this](QString const& text) { statusBar()->showMessage(text, 6500); };
    auto const unavailable = [this]() -> QString {
        if (m_playTimer.isActive())
            return tr("Pause playback before replacing colours.");
        if (m_dbReadOnly)
            return tr("This scene is open to look at. Its artwork was not changed.");
        if (!m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            return tr("Use Replace Selected Artwork Colour in a standalone Animation scene.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it.");
        if (m_canvas->planeInputActive() || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before replacing colours.");
        if (!m_canvas->isVisible() || m_canvas->visibleRegion().isEmpty() || m_canvas->tool() != Canvas::Select)
            return tr("Select vector artwork in the visible main Camera or Drawing view first.");
        int const layer = m_canvas->currentLayer();
        if (m_canvas->hiddenInView(layer))
            return tr("Show the drawing layer in Camera before replacing colours.");
        return {};
    };
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }

    auto* const document = m_document;
    auto* const canvas = m_canvas;
    QString const scenePath = m_path;
    int const layerIndex = canvas->currentLayer(), frame = canvas->currentFrame();
    auto const selectedArt = canvas->art();
    Scene const& scene = document->scene();
    if (layerIndex < 0 || layerIndex >= scene.layers.size() || frame < 0 || frame >= scene.frameCount()) {
        notice(tr("Select vector artwork in an exposed drawing first."));
        return;
    }
    Layer const& layer = scene.layers[layerIndex];
    int const drawingIndex = layer.drawingAt(frame);
    if (drawingIndex < 0 || drawingIndex >= layer.drawings.size()) {
        notice(tr("This frame has no editable drawing."));
        return;
    }
    Document::ArtworkColourSelection const choice{layer.id, frame, layer.drawings[drawingIndex].editIdentity, canvas->selectedObjects()};
    auto const plan = document->inspectArtworkColour(choice);
    if (!plan.issue.isEmpty()) {
        notice(plan.issue);
        return;
    }

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("ReplaceSelectedArtworkColourDialog"));
    dialog.setWindowTitle(tr("Replace Selected Artwork Colour"));
    auto* const column = new QVBoxLayout(&dialog);
    auto* const instructions = plain(tr("Replace one exact palette swatch on the selected vector artwork. This does not edit the palettes or any other drawing."), &dialog);
    instructions->setWordWrap(true);
    column->addWidget(instructions);
    QLocale const locale;
    auto number = [&](int value) { return locale.toString(value); };
    auto* const owner = new ElidedLabel(&dialog);
    owner->setObjectName(QStringLiteral("ArtworkColourOwner"));
    owner->setTextFormat(Qt::PlainText);
    owner->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const layerDetails = tr("Layer %1: %2").arg(number(layerIndex + 1), layer.name);
    QString const drawDetails = layer.drawings[drawingIndex].name.isEmpty()
        ? tr("Drawing %1").arg(number(drawingIndex + 1))
        : tr("Drawing %1: %2").arg(number(drawingIndex + 1), layer.drawings[drawingIndex].name);
    QString const scope = tr("%1  ·  %2  ·  Frame %3").arg(layerDetails, drawDetails, number(frame + 1));
    owner->setFullText(scope, tooltip(scope), tr("Selected artwork"), tr("Selected artwork"));
    column->addWidget(owner);
    QString const exposure = plan.framesUsingDrawing == 1
        ? tr("This drawing is used once in the scene.")
        : tr("This drawing is used on %1 frames. Its held and repeated appearances will use the new swatch.").arg(number(plan.framesUsingDrawing));
    auto* const held = plain(exposure, &dialog);
    held->setObjectName(QStringLiteral("ArtworkColourExposures"));
    held->setWordWrap(true);
    column->addWidget(held);

    auto* const form = new QFormLayout;
    auto buildChoice = [&](QString const& object, QString const& name) {
        auto* const combo = new QComboBox(&dialog);
        combo->setObjectName(object);
        combo->setAccessibleName(name);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(14);
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return combo;
    };
    auto* const source = buildChoice(QStringLiteral("ArtworkColourSource"), tr("Source swatch"));
    auto* const replacement = buildChoice(QStringLiteral("ArtworkColourReplacement"), tr("Replacement swatch"));
    auto addSwatch = [&](QComboBox* combo, int id) {
        Swatch const* const swatch = scene.findSwatch(id);
        if (!swatch)
            return;
        QString const line = tr("%1 (swatch %2) · %3").arg(swatch->name, number(id), scene.paletteNames.value(swatch->palette));
        combo->addItem(chip(swatch->color), line, id);
        combo->setItemData(combo->count() - 1, tooltip(tr("%1 · %2").arg(line, swatch->color.name(QColor::HexArgb))), Qt::ToolTipRole);
    };
    for (auto const& use : plan.sources)
        addSwatch(source, use.swatch);
    int const hand = source->findData(canvas->swatch());
    if (hand >= 0)
        source->setCurrentIndex(hand);
    replacement->addItem(tr("Choose a replacement swatch"), Scene::kNoSwatch);
    for (int id : plan.destinations)
        addSwatch(replacement, id);
    form->addRow(tr("Replace:"), source);
    form->addRow(tr("With:"), replacement);
    column->addLayout(form);

    auto* const affected = plain({}, &dialog);
    affected->setObjectName(QStringLiteral("ArtworkColourCounts"));
    affected->setWordWrap(true);
    column->addWidget(affected);
    if (plan.skipped > 0) {
        auto* const skipped = plain(plan.skipped == 1 ? tr("1 selected object is ineligible and will stay unchanged.")
                                                     : tr("%1 selected objects are ineligible and will stay unchanged.").arg(number(plan.skipped)),
                                    &dialog);
        skipped->setObjectName(QStringLiteral("ArtworkColourSkipped"));
        skipped->setWordWrap(true);
        skipped->setToolTip(tr("Locked, hidden, protected, linked and unsupported artwork or swatch styles are not changed."));
        skipped->setAccessibleDescription(skipped->toolTip());
        column->addWidget(skipped);
    }

    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = footer->addButton(tr("Replace Colour"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("ArtworkColourApply"));
    apply->setAutoDefault(false);
    footer->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    column->addWidget(footer);
    connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(footer, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    QString const staleMessage = tr("The scene, active frame or selection changed. Close this dialog and select the artwork again.");
    bool stale = false;
    auto refresh = [&] {
        for (auto* combo : {source, replacement})
            combo->setToolTip(combo->currentData(Qt::ToolTipRole).toString());
        if (stale) {
            affected->setText(staleMessage);
            apply->setEnabled(false);
            return;
        }
        int const from = source->currentData().toInt(), to = replacement->currentData().toInt();
        auto const use = std::find_if(plan.sources.cbegin(), plan.sources.cend(), [&](auto const& candidate) { return candidate.swatch == from; });
        if (use == plan.sources.cend()) {
            affected->clear();
            apply->setEnabled(false);
            return;
        }
        QString const strokes = use->strokes == 1 ? tr("1 stroke") : tr("%1 strokes").arg(number(use->strokes));
        QString const fills = use->fills == 1 ? tr("1 filled area") : tr("%1 filled areas").arg(number(use->fills));
        bool const ready = from != to && plan.destinations.contains(to);
        QString summary = tr("Matching selection: %1, %2.").arg(strokes, fills);
        if (!ready)
            summary += tr(" Choose a different replacement swatch.");
        affected->setText(summary);
        apply->setEnabled(ready);
    };
    auto const invalidate = [&] { stale = true; refresh(); };
    auto const sameDrawing = [&] {
        if (m_canvas != canvas || m_document != document || m_path != scenePath || canvas->art() != selectedArt
            || canvas->tool() != Canvas::Select || canvas->currentLayer() != layerIndex || canvas->currentFrame() != frame
            || !canvas->isVisible() || canvas->visibleRegion().isEmpty())
            return false;
        auto const& now = document->scene();
        if (layerIndex >= now.layers.size() || now.layers[layerIndex].id != choice.layerId)
            return false;
        auto const& owning = now.layers[layerIndex];
        int const at = owning.drawingAt(frame);
        return at >= 0 && at < owning.drawings.size() && owning.drawings[at].editIdentity == choice.drawingIdentity;
    };
    auto const stillSelected = [&] { return sameDrawing() && canvas->selectedObjects() == choice.objects; };
    connect(source, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(replacement, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(document, &Document::changed, &dialog, invalidate);
    connect(document, &Document::resetDone, &dialog, invalidate);
    connect(document, &Document::levelChanged, &dialog, invalidate);
    connect(canvas, &Canvas::currentCellChanged, &dialog, [&] { if (!stillSelected()) invalidate(); });
    connect(canvas, &Canvas::toolChanged, &dialog, invalidate);
    connect(canvas, &Canvas::selectionChanged, &dialog, [&] { if (!stillSelected()) invalidate(); });

    refresh();
    dialog.resize(QSize(560, 285).boundedTo(screen()->availableGeometry().size() - QSize(26, 30)));
    replacement->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || !stillSelected()) {
        notice(staleMessage);
        return;
    }
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }
    int const from = source->currentData().toInt(), to = replacement->currentData().toInt();
    if (!document->replaceArtworkColour(choice, from, to)) {
        notice(staleMessage);
        return;
    }
    // An ordinary first refresh on this frame may clear the selection; keep the exact still-owned marks.
    if (sameDrawing() && canvas->selectedObjects() != choice.objects)
        canvas->selectObjects(choice.objects);
    notice(tr("Colour replaced on matching selected artwork. Other drawings and palettes stayed unchanged."));
}
