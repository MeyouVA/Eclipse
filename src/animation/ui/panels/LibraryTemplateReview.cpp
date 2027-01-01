#include "animation/ui/panels/LibraryView.h"
#include "model/document/Commands.h"
#include "model/scene/LayerReferences.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QScreen>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {
QString layerKind(Layer const& layer)
{
    if (layer.showsSymbol())
        return LibraryView::tr("Symbol instance");
    switch (layer.kind) {
    case Layer::DrawingLayer: return LibraryView::tr("Drawing");
    case Layer::Peg: return LibraryView::tr("Peg");
    case Layer::Camera: return LibraryView::tr("Camera");
    case Layer::Sound: return LibraryView::tr("Sound");
    case Layer::ColourCard: return LibraryView::tr("Colour card");
    case Layer::Group: return LibraryView::tr("Group");
    case Layer::Bone: return LibraryView::tr("Bone");
    case Layer::Quadmap: return LibraryView::tr("Quadmap");
    case Layer::Annotation: return LibraryView::tr("Annotation");
    }
    return LibraryView::tr("Layer");
}

QString paletteRule()
{
    switch (Scene::pasteColours()) {
    case Scene::CopyPalettes:
        return LibraryView::tr("Colours: reuse matching names and colours in the same named palette; copy other used colours.");
    case Scene::UpdateColours:
        return LibraryView::tr("Colours: update existing swatches with matching names. This can change the colour of existing artwork.");
    case Scene::NewColours:
        return LibraryView::tr("Colours: create new swatches for the used colours; do not reuse the scene’s named swatches.");
    default:
        return LibraryView::tr("Colours: reuse swatches whose names and colours match; add other used colours.");
    }
}

QString fullTextTip(QString const& text)
{
    return QStringLiteral("<qt>%1</qt>").arg(text.toHtmlEscaped());
}
}

void LibraryView::reviewTemplateInsertion(int frame)
{
    QString const path = currentTemplate();
    if (!m_document || !isTemplate(path))
        return;
    // Use only the already loaded Library preview. In particular this review never opens linked files.
    if (m_shownPath != path) {
        QMessageBox::information(this, tr("Template Insertion Review"),
            tr("There is no readable preview of this template. Refresh the Library and review it again."));
        return;
    }
    Scene const& source = m_shown;
    Scene const& target = m_document->scene();
    auto const insertions = target.templateLayerInsertions(source);
    int const start = std::clamp(frame, 0, target.frameCount() - 1);
    qint64 const last = qint64(start) + source.frameCount();
    qint64 const length = std::max(qint64(target.frameCount()), last);
    qsizetype const camerasSkipped = source.layers.size() - insertions.size();

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("TemplateInsertionReview"));
    dialog.setWindowTitle(tr("Template Insertion Review"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const heading = new QLabel(tr("Layer template: %1").arg(QFileInfo(path).completeBaseName()), &dialog);
    heading->setObjectName(QStringLiteral("TemplateInsertionReviewAsset"));
    heading->setTextFormat(Qt::PlainText);
    heading->setWordWrap(true);
    heading->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(heading);

    auto* const summary = new QLabel(
        tr("As new layers: %1 of %2 layers · Frames %3–%4 · Scene length: %5 → %6 frames")
            .arg(insertions.size()).arg(source.layers.size()).arg(start + 1).arg(last).arg(target.frameCount()).arg(length), &dialog);
    summary->setObjectName(QStringLiteral("TemplateInsertionReviewSummary"));
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    auto* const list = new QTreeWidget(&dialog);
    list->setObjectName(QStringLiteral("TemplateInsertionReviewLayers"));
    list->setAccessibleName(tr("Template layers and their insertion results"));
    list->setHeaderLabels({tr("Template layer"), tr("Kind"), tr("As new layers")});
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setAllColumnsShowFocus(true);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(list, 2);

    QSet<int> broughtIds;
    for (auto const& insertion : insertions)
        broughtIds.insert(source.layers[insertion.source].id);
    int unmappedParents = 0;
    int unmappedMattes = 0;
    int unmappedDrivers = 0;
    qsizetype plan = 0;
    for (qsizetype i = 0; i < source.layers.size(); ++i) {
        Layer const& layer = source.layers[i];
        bool const add = plan < insertions.size() && insertions[plan].source == i;
        QString const name = layer.name.isEmpty() ? tr("(unnamed)") : layer.name;
        QString outcome = tr("Skipped: scene already has a camera");
        if (add) {
            QString const inserted = insertions[plan++].name;
            outcome = inserted.isEmpty() ? tr("Add unnamed layer") : tr("Add %1").arg(inserted);
            if (layer.parent > 0 && !broughtIds.contains(layer.parent))
                ++unmappedParents;
            for (Effect const& effect : layer.effects)
                if (effect.matte > 0 && !broughtIds.contains(effect.matte))
                    ++unmappedMattes;
            LayerReferences::each(layer, [&](LayerReferences::Kind kind, int id) {
                if ((kind == LayerReferences::DriverSource || kind == LayerReferences::ReactionSource) && id > 0 && !broughtIds.contains(id))
                    ++unmappedDrivers;
            });
        }
        auto* const item = new QTreeWidgetItem(list,
            {tr("%1. %2").arg(i + 1).arg(name), layerKind(layer), outcome});
        for (int column = 0; column < list->columnCount(); ++column)
            item->setToolTip(column, fullTextTip(item->text(column)));
    }

    QStringList notes;
    notes << tr("Read-only snapshot of the loaded Library preview and the current scene. Refresh the Library if the template or its linked files changed.")
          << tr("Nothing is inserted here. This report describes Paste Special → As new layers with drawings, keyframes and scene extension enabled. Ordinary Insert or drag-and-drop can follow different template preferences.");
    if (camerasSkipped > 0)
        notes << tr("Camera layers skipped: %1. The existing scene camera is kept.").arg(camerasSkipped);
    if (source.fps != target.fps)
        notes << tr("Template: %1 fps. Scene: %2 fps. Insertion keeps the frame count, not the duration in seconds.")
                     .arg(QString::number(source.fps, 'g', QLocale::FloatingPointShortest),
                          QString::number(target.fps, 'g', QLocale::FloatingPointShortest));
    notes << paletteRule();

    QSet<QString> sceneSymbols;
    for (auto const& symbol : target.symbols)
        sceneSymbols.insert(symbol.name);
    QStringList reused;
    if (Scene::pasteSymbolsIfMissing())
        for (auto const& symbol : source.symbols)
            if (sceneSymbols.contains(symbol.name))
                reused << symbol.name;
    if (!source.symbols.isEmpty())
        notes << tr("New symbol definitions: %1. Existing symbols reused by exact name: %2.")
                     .arg(source.symbols.size() - reused.size()).arg(reused.size());
    if (!reused.isEmpty())
        notes << reused.join(u'\n');

    notes << tr("Layer insertion does not carry custom Node View nodes, cables or backdrops.");
    if (!source.graph.isEmpty())
        notes << tr("Custom nodes in the loaded template: %1. Cables: %2. These are not inserted.")
                     .arg(source.graph.nodes.size()).arg(source.graph.cables.size());
    if (!target.graph.isEmpty())
        notes << tr("The destination uses a custom Node View graph. Added layers are not connected to it by this operation.");
    if (unmappedParents || unmappedMattes || unmappedDrivers)
        notes << tr("References to layers not inserted: %1 parent attachments, %2 effect mattes, %3 driver inputs. Check these connections before relying on the result.")
                     .arg(unmappedParents).arg(unmappedMattes).arg(unmappedDrivers);

    QStringList const files = source.externalFiles();
    notes << tr("Direct media and reference files recorded in the loaded template: %1. Availability and nested dependencies are not checked.")
                 .arg(files.size());
    if (!files.isEmpty()) {
        QStringList names;
        for (QString const& file : files)
            names << QFileInfo(QDir::fromNativeSeparators(file)).fileName();
        notes << names.join(u'\n');
    }

    auto* const details = new QPlainTextEdit(notes.join(QStringLiteral("\n\n")), &dialog);
    details->setObjectName(QStringLiteral("TemplateInsertionReviewDetails"));
    details->setAccessibleName(tr("Insertion notes and file references"));
    details->setReadOnly(true);
    details->setTabChangesFocus(true);
    layout->addWidget(details, 1);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    QRect const work = screen()->availableGeometry();
    dialog.resize(std::clamp(work.width() - 32, 1, 590), std::clamp(work.height() - 44, 1, 490));
    list->setFocus();
    dialog.exec();
}
