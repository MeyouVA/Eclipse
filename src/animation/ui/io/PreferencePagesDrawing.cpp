// Eclipse - the Preferences dialog: the Drawing and Colours pages.
#include "model/geometry/VectorizeOptions.h"
#include "animation/ui/window/MainWindow.h"
#include <functional>
#include <algorithm>
#include <cmath>
#include "actions/widgets/FormGroups.h"
#include <QApplication>
#include <QTimer>
#include <QPlainTextEdit>
#include <QCheckBox>
#include "animation/ui/panels/ColourEditor.h"
#include <QTabWidget>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QPushButton>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QDirIterator>
#include <QMessageBox>
#include <QSet>
#include <QStatusBar>
#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include "canvas/Canvas.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/timeline/FunctionView.h"
#include "animation/ui/views/PreviewManagerView.h"
#include "animation/ui/views/CoordView.h"
#include "actions/manager/ActionManager.h"
#include <QAction>
#include <QToolButton>
#include "animation/ui/panels/LibraryView.h"
#include "animation/ui/panels/SubstitutionPanel.h"
#include "animation/ui/io/MovieExport.h"
#include "animation/ui/panels/PalettePanel.h"
#include "animation/ui/io/ImportExportPrivate.h"
#include "animation/ui/views/NodeView.h"
#include "actions/theme/InterfaceColours.h"
#include <QHeaderView>
#include <QTreeWidget>
#include <QLibraryInfo>
#include <QTranslator>
#include <tuple>
#include "animation/ui/io/PreferenceWidgets.h"

void MainWindow::preferencesDrawing(PreferenceWidgets& w, QSettings& s, QDialog& dialog)
{
    // Drawing: the light table.
    w.drawing = new QGroupBox(tr("Drawing"), &dialog);
    w.wash = new QSpinBox(w.drawing);
    w.wash->setObjectName(QStringLiteral("PrefLightTableWash"));
    w.wash->setRange(10, 90);
    w.wash->setSuffix(tr(" %"));
    w.wash->setToolTip(tr("With the light table on: how strongly the layers that are not being drawn on show."));
    w.wash->setValue(m_canvas->lightTableWash());
    w.drawingLayout = new QFormLayout(w.drawing);
    w.drawingLayout->addRow(tr("Light table: other layers show at"), w.wash);
    w.lightWhite = new QSpinBox(w.drawing);
    w.lightWhite->setObjectName(QStringLiteral("PrefLightTableWhite"));
    w.lightWhite->setRange(0, 100);
    w.lightWhite->setSuffix(tr(" %"));
    w.lightWhite->setToolTip(tr("With the light table on: how far the colours of the other layers are washed toward white."));
    w.lightWhite->setValue(m_canvas->lightTableWhite());
    w.drawingLayout->addRow(tr("Light Table: Wash"), w.lightWhite);
    w.lightShade = new QCheckBox(tr("Light Table: Enable Shade"), w.drawing);
    w.lightShade->setObjectName(QStringLiteral("PrefLightTableShade"));
    w.lightShade->setToolTip(tr("With the light table on: a pale veil over the layers under the one drawn on, so it stands out."));
    w.lightShade->setChecked(m_canvas->lightTableShade());
    w.drawingLayout->addRow(w.lightShade);
    w.lightShadeCamera = new QCheckBox(tr("Light Table: Shade in Camera View"), w.drawing);
    w.lightShadeCamera->setObjectName(QStringLiteral("PrefLightTableShadeCamera"));
    w.lightShadeCamera->setToolTip(tr("The shade is shown in the Camera view too, not only in the Drawing view."));
    w.lightShadeCamera->setChecked(m_canvas->lightTableShadeCamera());
    w.lightShadeCamera->setEnabled(w.lightShade->isChecked());
    connect(w.lightShade, &QCheckBox::toggled, w.lightShadeCamera, &QWidget::setEnabled);
    w.drawingLayout->addRow(w.lightShadeCamera);
    w.backlightColour = new QPushButton(w.drawing);
    w.backlightColour->setObjectName(QStringLiteral("PrefBacklightColour"));
    auto showBacklight = [button = w.backlightColour](QColor const& colour) {
        button->setProperty("colour", colour);
        button->setStyleSheet(QStringLiteral("background-color: %1; border: 1px solid #202020; min-height: 16px; min-width: 60px;").arg(colour.name()));
    };
    showBacklight(s.value(QStringLiteral("prefs/backlightColour"), QColor(34, 34, 38)).value<QColor>());
    connect(w.backlightColour, &QPushButton::clicked, &dialog, [button = w.backlightColour, showBacklight, &dialog] {
        QColor const colour = ColourEditor::getColour(button->property("colour").value<QColor>(), &dialog, tr("Backlight Colour"));
        if (colour.isValid())
            showBacklight(colour);
    });
    w.backlightColour->setToolTip(tr("View > Backlight: the colour the drawings are shown in, as if lit from behind."));
    w.drawingLayout->addRow(tr("Backlight Colour"), w.backlightColour);
    w.drawingThumbnails = new QComboBox(w.drawing);
    w.drawingThumbnails->setObjectName(QStringLiteral("PrefDrawingThumbnails"));
    w.drawingThumbnails->addItem(tr("Left"), QStringLiteral("left"));
    w.drawingThumbnails->addItem(tr("Right"), QStringLiteral("right"));
    w.drawingThumbnails->addItem(tr("Top"), QStringLiteral("top"));
    w.drawingThumbnails->addItem(tr("Bottom"), QStringLiteral("bottom"));
    w.drawingThumbnails->addItem(tr("Hidden"), QStringLiteral("none"));
    w.drawingThumbnails->setCurrentIndex(std::max(0, w.drawingThumbnails->findData(s.value(QStringLiteral("prefs/drawingThumbnails"), QStringLiteral("left")).toString())));
    w.drawingThumbnails->setToolTip(tr("The Drawing window: the side its thumbnails of the layer's drawings are on."));
    w.drawingLayout->addRow(tr("Thumbnail View Location"), w.drawingThumbnails);
    w.gridColumns = new QSpinBox(w.drawing);
    w.gridColumns->setObjectName(QStringLiteral("PrefGridColumns"));
    w.gridColumns->setRange(0, 400);
    w.gridColumns->setSpecialValueText(tr("Square cells"));
    w.gridColumns->setToolTip(tr("Horizontal Divisions of the square grid: how many columns across the frame (Square cells: as wide as they are high)."));
    w.gridColumns->setValue(s.value(QStringLiteral("prefs/gridColumns"), 0).toInt());
    w.gridRows = new QSpinBox(w.drawing);
    w.gridRows->setObjectName(QStringLiteral("PrefGridRows"));
    w.gridRows->setRange(2, 400);
    w.gridRows->setToolTip(tr("Vertical Divisions of the square grid: how many rows down the frame."));
    w.gridRows->setValue(s.value(QStringLiteral("prefs/gridRows"), 24).toInt());
    QHBoxLayout* const divisions = new QHBoxLayout;
    divisions->addWidget(w.gridColumns);
    divisions->addWidget(w.gridRows);
    w.drawingLayout->addRow(tr("Square Grid: Horizontal and Vertical Divisions"), divisions);
    w.autoThumbnails = new QCheckBox(tr("Generate Thumbnails Automatically"), w.drawing);
    w.autoThumbnails->setObjectName(QStringLiteral("PrefAutoThumbnails"));
    w.autoThumbnails->setToolTip(tr("The Xsheet shows the thumbnails of the drawings when Eclipse starts."));
    w.autoThumbnails->setChecked(s.value(QStringLiteral("prefs/autoThumbnails"), false).toBool());
    w.drawingLayout->addRow(w.autoThumbnails);
    w.gridOnDefault = new QCheckBox(tr("Grid On By Default"), w.drawing);
    w.gridOnDefault->setObjectName(QStringLiteral("PrefGridOnDefault"));
    w.gridOnDefault->setToolTip(tr("The grid is shown when Eclipse starts."));
    w.gridOnDefault->setChecked(s.value(QStringLiteral("prefs/gridOnDefault"), false).toBool());
    w.drawingLayout->addRow(w.gridOnDefault);
    w.onTop = new QCheckBox(tr("Current drawing on top when Eclipse starts"), w.drawing);
    w.onTop->setObjectName(QStringLiteral("PrefDrawingOnTop"));
    w.onTop->setToolTip(tr("The layer being drawn on is shown over the others in the Camera view (View > Current Drawing on Top)."));
    w.onTop->setChecked(s.value(QStringLiteral("prefs/drawingOnTop"), false).toBool());
    w.drawingLayout->addRow(w.onTop);
    w.lineArtBitmap = new QCheckBox(tr("New drawing layers: line art in bitmap"), w.drawing);
    w.lineArtBitmap->setObjectName(QStringLiteral("PrefLineArtBitmap"));
    w.lineArtBitmap->setToolTip(tr("Add Drawing Layer starts with the line art painted in pixels rather than drawn in vectors."));
    w.lineArtBitmap->setChecked(s.value(QStringLiteral("prefs/lineArtBitmap"), false).toBool());
    w.drawingLayout->addRow(w.lineArtBitmap);
    w.pasteBehaviour = new QComboBox(w.drawing);
    w.pasteBehaviour->setObjectName(QStringLiteral("PrefPasteBehaviour"));
    w.pasteBehaviour->addItems({tr("Normal Paste"), tr("Always Paste in Centre"), tr("Paste in Centre if Outside")});
    w.pasteBehaviour->setToolTip(tr("Where Paste puts what is pasted in a drawing: where it was, or in the middle of the view."));
    w.pasteBehaviour->setCurrentIndex(std::clamp(s.value(QStringLiteral("prefs/pasteBehaviour"), 0).toInt(), 0, 2));
    w.drawingLayout->addRow(tr("Paste behaviour"), w.pasteBehaviour);
    w.selectLasso = new QCheckBox(tr("Select tool is lasso when Eclipse starts"), w.drawing);
    w.selectLasso->setObjectName(QStringLiteral("PrefSelectLasso"));
    w.selectLasso->setChecked(s.value(QStringLiteral("prefs/selectLasso"), true).toBool());
    w.drawingLayout->addRow(w.selectLasso);
    w.showStrokes = new QCheckBox(tr("Show strokes when Eclipse starts"), w.drawing);
    w.showStrokes->setObjectName(QStringLiteral("PrefShowStrokes"));
    w.showStrokes->setChecked(s.value(QStringLiteral("prefs/showStrokes"), false).toBool());
    w.drawingLayout->addRow(w.showStrokes);
    w.drawingCycle = new QCheckBox(tr("Drawing substitution goes round (cycle)"), w.drawing);
    w.drawingCycle->setObjectName(QStringLiteral("PrefDrawingCycle"));
    w.drawingCycle->setToolTip(tr("Substitute Drawing Next on the last drawing goes back to the first (and Previous on the first, to the last); off: it stops."));
    w.drawingCycle->setChecked(s.value(QStringLiteral("prefs/drawingCycle"), true).toBool());
    w.drawingLayout->addRow(w.drawingCycle);
    w.substitutionKeys = new QCheckBox(tr("Enforce Key Exposure"), w.drawing);
    w.substitutionKeys->setObjectName(QStringLiteral("PrefSubstitutionKeys"));
    w.substitutionKeys->setToolTip(tr("When enabled, substituting a drawing will create a key exposure at the selected frame."));
    w.substitutionKeys->setChecked(s.value(QStringLiteral("prefs/substitutionKeys"), true).toBool());
    w.drawingLayout->addRow(w.substitutionKeys);
    w.fieldsAcross = new QSpinBox(w.drawing);
    w.fieldsAcross->setObjectName(QStringLiteral("PrefFieldsAcross"));
    w.fieldsAcross->setRange(2, 64);
    w.fieldsAcross->setValue(s.value(QStringLiteral("prefs/fieldsAcross"), 12).toInt());
    w.fieldsDown = new QSpinBox(w.drawing);
    w.fieldsDown->setObjectName(QStringLiteral("PrefFieldsDown"));
    w.fieldsDown->setRange(2, 64);
    w.fieldsDown->setValue(s.value(QStringLiteral("prefs/fieldsDown"), 12).toInt());
    w.fields = new QHBoxLayout;
    w.fields->addWidget(w.fieldsAcross);
    w.fields->addWidget(new QLabel(tr("across,"), w.drawing));
    w.fields->addWidget(w.fieldsDown);
    w.fields->addWidget(new QLabel(tr("down"), w.drawing));
    w.fields->addStretch(1);
    w.drawingLayout->addRow(tr("Field grid: fields"), w.fields);
    w.closeGap = new QDoubleSpinBox(w.drawing);
    w.closeGap->setObjectName(QStringLiteral("PrefCloseGap"));
    w.closeGap->setRange(0.0, 50.0);
    w.closeGap->setDecimals(1);
    w.closeGap->setSuffix(tr(" pixels"));
    w.closeGap->setToolTip(tr("The gaps the paint bucket closes by itself, as Eclipse starts (0: none)."));
    w.closeGap->setValue(s.value(QStringLiteral("prefs/closeGap"), 2.0).toDouble());
    w.drawingLayout->addRow(tr("Auto gap closing on startup"), w.closeGap);
    w.ikIterations = new QSpinBox(w.drawing);
    w.ikIterations->setObjectName(QStringLiteral("PrefIkIterations"));
    w.ikIterations->setRange(1, 500);
    w.ikIterations->setToolTip(tr("The IK tool: how many times at most it goes round the chain of bones, turning each to bring the tip nearer."));
    w.ikIterations->setValue(s.value(QStringLiteral("prefs/ikIterations"), 24).toInt());
    w.drawingLayout->addRow(tr("IK: most iterations"), w.ikIterations);
    w.ikError = new QDoubleSpinBox(w.drawing);
    w.ikError->setObjectName(QStringLiteral("PrefIkError"));
    w.ikError->setRange(0.001, 50.0);
    w.ikError->setDecimals(3);
    w.ikError->setToolTip(tr("The IK tool: how near the pointer the tip must come for it to stop (scene units)."));
    w.ikError->setValue(s.value(QStringLiteral("prefs/ikError"), 0.2).toDouble());
    w.drawingLayout->addRow(tr("IK: near enough"), w.ikError);
    w.ikStopAtIntersection = new QCheckBox(tr("IK: stop at first intersection"), w.drawing);
    w.ikStopAtIntersection->setObjectName(QStringLiteral("PrefIkStopAtIntersection"));
    w.ikStopAtIntersection->setToolTip(tr("A chain stops at the first layer more than one chain hangs from (a body the arms and legs share)."));
    w.ikStopAtIntersection->setChecked(s.value(QStringLiteral("prefs/ikStopAtIntersection"), true).toBool());
    w.drawingLayout->addRow(w.ikStopAtIntersection);
    w.ikAllChains = new QCheckBox(tr("IK: consider all chains (advanced manipulation)"), w.drawing);
    w.ikAllChains->setObjectName(QStringLiteral("PrefIkAllChains"));
    w.ikAllChains->setToolTip(tr("A chain goes on up past layers other chains hang from, to the top or a nail."));
    w.ikAllChains->setChecked(s.value(QStringLiteral("prefs/ikAllChains"), false).toBool());
    w.drawingLayout->addRow(w.ikAllChains);
    w.ikRetry = new QDoubleSpinBox(w.drawing);
    w.ikRetry->setObjectName(QStringLiteral("PrefIkRetry"));
    w.ikRetry->setRange(0.0, 0.5);
    w.ikRetry->setDecimals(3);
    w.ikRetry->setSingleStep(0.01);
    w.ikRetry->setToolTip(tr("Out of reach: tried again so much nearer each time (a share of the way); smaller is closer but slower. 0: not tried again."));
    w.ikRetry->setValue(s.value(QStringLiteral("prefs/ikRetry"), 0.05).toDouble());
    w.drawingLayout->addRow(tr("IK: out of reach retry increment"), w.ikRetry);
    w.ikLimitWeight = new QDoubleSpinBox(w.drawing);
    w.ikLimitWeight->setObjectName(QStringLiteral("PrefIkLimitWeight"));
    w.ikLimitWeight->setRange(0.0, 1.0);
    w.ikLimitWeight->setDecimals(4);
    w.ikLimitWeight->setSingleStep(0.0005);
    w.ikLimitWeight->setToolTip(tr("Min/Max Angle Constraint Weight: how far past its limits a part may still be pushed (0: not at all)."));
    w.ikLimitWeight->setValue(s.value(QStringLiteral("prefs/ikLimitWeight"), 0.0).toDouble());
    w.drawingLayout->addRow(tr("IK: Min/Max Angle Constraint Weight"), w.ikLimitWeight);
    w.morphQuality = new QDoubleSpinBox(w.drawing);
    w.morphQuality->setObjectName(QStringLiteral("PrefMorphQuality"));
    w.morphQuality->setRange(0.0, 1.0);
    w.morphQuality->setDecimals(2);
    w.morphQuality->setSingleStep(0.05);
    w.morphQuality->setToolTip(tr("The quality each new morphing sequence starts with: how finely its lines and outlines in between follow the "
                                  "key drawings."));
    w.morphQuality->setValue(s.value(QStringLiteral("prefs/morphQuality"), 0.2).toDouble());
    w.drawingLayout->addRow(tr("Morphing Quality"), w.morphQuality);
    w.vectorizeStyle = new QComboBox(w.drawing);
    w.vectorizeStyle->setObjectName(QStringLiteral("PrefVectorizeStyle"));
    w.vectorizeStyle->addItems(Vectorize::styleNames());
    w.vectorizeStyle->setCurrentText(s.value(QStringLiteral("prefs/vectorizeStyle"), QStringLiteral("Default Style")).toString());
    w.vectorizeStyle->setToolTip(tr("What imported and scanned pictures are vectorised with (choosing one sets aside the Vectorization Parameters kept)."));
    w.drawingLayout->addRow(tr("Vectorization Style:"), w.vectorizeStyle);
    w.pdfSeparateLayers = new QCheckBox(tr("PDF/Illustrator Import as Separate Layers"), w.drawing);
    w.pdfSeparateLayers->setObjectName(QStringLiteral("PrefPdfSeparateLayers"));
    w.pdfSeparateLayers->setChecked(s.value(QStringLiteral("prefs/pdfSeparateLayers"), true).toBool());
    w.drawingLayout->addRow(QString(), w.pdfSeparateLayers);
    w.pdfCmyk = new QCheckBox(tr("Support CMYK in PDF/Illustrator Import"), w.drawing);
    w.pdfCmyk->setObjectName(QStringLiteral("PrefPdfCmyk"));
    w.pdfCmyk->setChecked(s.value(QStringLiteral("prefs/pdfCmyk"), true).toBool());
    w.drawingLayout->addRow(QString(), w.pdfCmyk);
    w.thumbnails = new QSpinBox(w.drawing);
    w.thumbnails->setObjectName(QStringLiteral("PrefThumbnailSize"));
    w.thumbnails->setRange(50, 200);
    w.thumbnails->setSuffix(tr(" %"));
    w.thumbnails->setToolTip(tr("How big the pictures are in the Library and in Drawing Substitution."));
    w.thumbnails->setValue(s.value(QStringLiteral("prefs/thumbnailSize"), 100).toInt());
    w.drawingLayout->addRow(tr("Thumbnail size"), w.thumbnails);
    w.lineOpacity = new QSpinBox(w.drawing);
    w.lineOpacity->setObjectName(QStringLiteral("PrefPencilLinesOpacity"));
    w.lineOpacity->setRange(0, 100);
    w.lineOpacity->setSuffix(tr(" %"));
    w.lineOpacity->setToolTip(tr("How strongly pencil lines show in the views (what is exported is not changed)."));
    w.lineOpacity->setValue(s.value(QStringLiteral("prefs/pencilLinesOpacity"), 100).toInt());
    w.drawingLayout->addRow(tr("Pencil lines opacity"), w.lineOpacity);
    w.bitmapCanvas = new QSpinBox(w.drawing);
    w.bitmapCanvas->setObjectName(QStringLiteral("PrefBitmapCanvas"));
    w.bitmapCanvas->setRange(100, 400);
    w.bitmapCanvas->setSuffix(tr(" %"));
    w.bitmapCanvas->setToolTip(tr("Default Canvas for Bitmap Layers: how much of the scene's frame the pixels of a new bitmap drawing cover."));
    w.bitmapCanvas->setValue(s.value(QStringLiteral("prefs/bitmapCanvas"), 150).toInt());
    // Its height apart, how fine the pixels are, and the area it is based on.
    w.bitmapCanvasHeight = new QSpinBox(w.drawing);
    w.bitmapCanvasHeight->setObjectName(QStringLiteral("PrefBitmapCanvasHeight"));
    w.bitmapCanvasHeight->setRange(100, 400);
    w.bitmapCanvasHeight->setSuffix(tr(" %"));
    w.bitmapCanvasHeight->setToolTip(tr("Canvas Height: how much of the area's height the pixels of a new bitmap drawing cover."));
    w.bitmapCanvasHeight->setValue(s.value(QStringLiteral("prefs/bitmapCanvasHeight"), w.bitmapCanvas->value()).toInt());
    w.bitmapCanvas->setToolTip(tr("Canvas Width: how much of the area's width the pixels of a new bitmap drawing cover."));
    w.canvasSize = new QHBoxLayout;
    w.canvasSize->addWidget(new QLabel(tr("Width"), w.drawing));
    w.canvasSize->addWidget(w.bitmapCanvas, 1);
    w.canvasSize->addWidget(new QLabel(tr("Height"), w.drawing));
    w.canvasSize->addWidget(w.bitmapCanvasHeight, 1);
    w.drawingLayout->addRow(tr("Bitmap canvas size"), w.canvasSize);
    w.bitmapPpi = new QSpinBox(w.drawing);
    w.bitmapPpi->setObjectName(QStringLiteral("PrefBitmapPpi"));
    w.bitmapPpi->setRange(18, 1200);
    w.bitmapPpi->setSuffix(tr(" ppi"));
    w.bitmapPpi->setToolTip(tr("How fine the pixels of new bitmap drawings are: 72 ppi is a pixel for each unit of the scene (at the layer's own resolution)."));
    w.bitmapPpi->setValue(s.value(QStringLiteral("prefs/bitmapPpi"), 72).toInt());
    w.drawingLayout->addRow(tr("Bitmap resolution"), w.bitmapPpi);
    w.bitmapCameraDensity = new QCheckBox(tr("Pixel Density Proportional to Camera"), w.drawing);
    w.bitmapCameraDensity->setObjectName(QStringLiteral("PrefBitmapCameraDensity"));
    w.bitmapCameraDensity->setToolTip(tr("New bitmap art made in the Camera view uses the camera's zoom to choose its pixel density."));
    w.bitmapCameraDensity->setChecked(s.value(QStringLiteral("prefs/bitmapCameraDensity"), false).toBool());
    w.drawingLayout->addRow(w.bitmapCameraDensity);
    w.canvasBasis = new QComboBox(w.drawing);
    w.canvasBasis->setObjectName(QStringLiteral("PrefBitmapCanvasBasis"));
    w.canvasBasis->addItems({tr("The Scene's Frame"), tr("Based on the Area Covered by the Camera"), tr("Camera Move over Current")});
    w.canvasBasis->setToolTip(tr("What the canvas of a new bitmap drawing is sized from: the scene's frame; the area the camera covers on the frame;\n"
                               "or all the camera covers as it moves over the scene."));
    w.canvasBasis->setCurrentIndex(std::clamp(s.value(QStringLiteral("prefs/bitmapCanvasBasis"), 0).toInt(), 0, 2));
    w.drawingLayout->addRow(tr("Bitmap canvas from"), w.canvasBasis);
    // The w.drawing tool in hand when Eclipse starts.
    w.initialTool = new QComboBox(w.drawing);
    w.initialTool->setObjectName(QStringLiteral("PrefInitialTool"));
    w.initialTool->setToolTip(tr("Initial Drawing Tool: the tool in hand when Eclipse starts."));
    for (char const* id : {"ToolBrush", "ToolPencil", "ToolSelect", "ToolCutter", "ToolContourEditor", "ToolEraser", "ToolPaint", "ToolLine",
                           "ToolRectangle", "ToolEllipse", "ToolPolyline", "ToolStroke", "ToolText"})
        if (QAction* const action = m_actions->action(QLatin1String(id)))
            w.initialTool->addItem(action->text().remove(QLatin1Char('&')), QLatin1String(id));
    w.initialTool->setCurrentIndex(std::max(0, w.initialTool->findData(s.value(QStringLiteral("prefs/initialTool"), QStringLiteral("ToolBrush")).toString())));
    w.drawingLayout->addRow(tr("Initial drawing tool"), w.initialTool);
    w.scalePencil = new QCheckBox(tr("Scale pencil line thickness"), w.drawing);
    w.scalePencil->setObjectName(QStringLiteral("PrefScalePencilThickness"));
    w.scalePencil->setToolTip(tr("The Select tool's Scale Pencil Line Thickness is on to begin with: pencil lines scaled get thicker or thinner."));
    w.scalePencil->setChecked(s.value(QStringLiteral("prefs/scalePencilThickness"), false).toBool());
    w.drawingLayout->addRow(w.scalePencil);

    Q_UNUSED(s);
    Q_UNUSED(dialog);
    auto named = [&w](char const* name) -> QObject* { return w.drawing->findChild<QWidget*>(QLatin1String(name)); };
    FormGroups::arrange(*w.drawingLayout, {
        {tr("Drawing Tools"), {named("PrefInitialTool"), named("PrefCloseGap"), named("PrefPasteBehaviour"), named("PrefSelectLasso"), named("PrefShowStrokes"), named("PrefScalePencilThickness"), named("PrefPencilLinesOpacity"), named("PrefDrawingCycle"), named("PrefSubstitutionKeys"), named("PrefMorphQuality")}},
        {tr("Drawing View"), {named("PrefDrawingOnTop"), named("PrefDrawingThumbnails"), named("PrefAutoThumbnails"), named("PrefThumbnailSize"), named("PrefGridOnDefault"), w.gridColumns, w.fields}},
        {tr("Light Table"), {named("PrefLightTableWash"), named("PrefLightTableWhite"), named("PrefLightTableShade"), named("PrefLightTableShadeCamera"), named("PrefBacklightColour")}},
        {tr("Bitmap Drawings"), {named("PrefLineArtBitmap"), w.canvasSize, named("PrefBitmapPpi"), named("PrefBitmapCameraDensity"), named("PrefBitmapCanvasBasis")}},
        {tr("Inverse Kinematics"), {named("PrefIkIterations"), named("PrefIkError"), named("PrefIkStopAtIntersection"), named("PrefIkAllChains"), named("PrefIkRetry"), named("PrefIkLimitWeight")}},
        {tr("Importing and Exporting"), {named("PrefVectorizeStyle"), named("PrefPdfSeparateLayers"), named("PrefPdfCmyk")}},
    });
}

void MainWindow::preferencesColours(PreferenceWidgets& w, QSettings& s, QDialog& dialog)
{
    // Colours: of the view round the frame, and of the onion skin.
    w.colours = new QGroupBox(tr("Colours"), &dialog);
    w.coloursLayout = new QFormLayout(w.colours);
    auto colourButton = [&](char const* name, QColor const& now, QString const& title) {
        QPushButton* const button = new QPushButton(w.colours);
        button->setObjectName(QLatin1String(name));
        auto show = [button](QColor const& colour) {
            button->setProperty("colour", colour);
            button->setStyleSheet(QStringLiteral("background-color: %1; border: 1px solid #202020; min-height: 16px; min-width: 60px;").arg(colour.name()));
        };
        show(now);
        connect(button, &QPushButton::clicked, &dialog, [button, show, title, &dialog] {
            QColor const chosen = ColourEditor::getColour(button->property("colour").value<QColor>(), &dialog, title);
            if (chosen.isValid())
                show(chosen);
        });
        return button;
    };
    w.backdrop = colourButton("PrefBackdrop", m_canvas->backdrop(), tr("Around the Frame"));
    w.onionBefore = colourButton("PrefOnionBefore", m_canvas->onionBefore(), tr("Onion Skin: Before"));
    w.onionAfter = colourButton("PrefOnionAfter", m_canvas->onionAfter(), tr("Onion Skin: After"));
    w.borderColour = colourButton("PrefViewBorderColour", currentViewBorderColour(), tr("Current View Border"));
    w.boneColour = colourButton("PrefBoneColour", m_canvas->boneColour(), tr("Default Bone Colour"));
    w.boneSelected = colourButton("PrefBoneSelectedColour", m_canvas->boneSelectedColour(), tr("Selected Bone Colour"));
    w.coloursLayout->addRow(tr("Camera view, around the frame"), w.backdrop);
    w.coloursLayout->addRow(tr("Onion skin, drawings before"), w.onionBefore);
    w.coloursLayout->addRow(tr("Onion skin, drawings after"), w.onionAfter);
    w.coloursLayout->addRow(tr("Current view border"), w.borderColour);
    w.coloursLayout->addRow(tr("Bones"), w.boneColour);
    w.coloursLayout->addRow(tr("Bone or joint picked"), w.boneSelected);
    w.ikControl = colourButton("PrefIkControl", m_canvas->ikColour(0), tr("IK Control Colour"));
    w.ikMinColour = colourButton("PrefIkMinColour", m_canvas->ikColour(1), tr("IK Min Control Colour"));
    w.ikMaxColour = colourButton("PrefIkMaxColour", m_canvas->ikColour(2), tr("IK Max Control Colour"));
    w.coloursLayout->addRow(tr("IK control"), w.ikControl);
    w.coloursLayout->addRow(tr("IK least angle"), w.ikMinColour);
    w.coloursLayout->addRow(tr("IK greatest angle"), w.ikMaxColour);
    w.bonesAsJoints = new QCheckBox(tr("Display Armatures as a Joint Representation"), w.colours);
    w.bonesAsJoints->setObjectName(QStringLiteral("PrefBonesAsJoints"));
    w.bonesAsJoints->setToolTip(tr("Bones are shown as their joints joined by a line, not as kites."));
    w.bonesAsJoints->setChecked(s.value(QStringLiteral("prefs/bonesAsJoints"), false).toBool());
    w.coloursLayout->addRow(w.bonesAsJoints);
    w.highlightIntensity = new QSpinBox(w.colours);
    w.highlightIntensity->setObjectName(QStringLiteral("PrefHighlightIntensity"));
    w.highlightIntensity->setRange(0, 100);
    w.highlightIntensity->setSuffix(QStringLiteral(" %"));
    w.highlightIntensity->setToolTip(tr("Highlight Intensity: how strongly the selected layer is tinted with the Highlighting colour (the Transform tool)."));
    w.highlightIntensity->setValue(s.value(QStringLiteral("prefs/highlightIntensity"), 35).toInt());
    w.coloursLayout->addRow(tr("Highlight Intensity"), w.highlightIntensity);
    w.highlightColourOpacity = new QSpinBox(w.colours);
    w.highlightColourOpacity->setObjectName(QStringLiteral("PrefHighlightColourOpacity"));
    w.highlightColourOpacity->setRange(0, 100);
    w.highlightColourOpacity->setSuffix(QStringLiteral(" %"));
    w.highlightColourOpacity->setToolTip(tr("Colour HighLight Mode Opacity: with Highlight Selected Colour, how much of the other colours shows."));
    w.highlightColourOpacity->setValue(s.value(QStringLiteral("prefs/highlightColourOpacity"), 18).toInt());
    w.coloursLayout->addRow(tr("Colour HighLight Mode Opacity"), w.highlightColourOpacity);
    // And every colour the views paint with, grouped as the views are: double-click one to change it.
    w.viewColours = new QTreeWidget(w.colours);
    w.viewColours->setObjectName(QStringLiteral("PrefInterfaceColours"));
    w.viewColours->setHeaderLabels({tr("Colour"), QString()});
    w.viewColours->setRootIsDecorated(true);
    w.viewColours->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    w.viewColours->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    w.viewColours->header()->resizeSection(1, 60);
    w.viewColours->setMinimumHeight(220);
    auto showColour = [](QTreeWidgetItem* item, QColor const& colour) {
        item->setData(1, Qt::UserRole, colour);
        QPixmap swatch(40, 14);
        swatch.fill(colour);
        item->setIcon(1, QIcon(swatch));
        item->setToolTip(1, colour.name(colour.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb));
    };
    {
        QHash<QString, QTreeWidgetItem*> groups;
        for (InterfaceColours::Entry const& e : InterfaceColours::entries()) {
            QString const group = tr(e.group);
            QTreeWidgetItem*& parent = groups[group];
            if (!parent) {
                parent = new QTreeWidgetItem(w.viewColours, {group});
                parent->setFlags(Qt::ItemIsEnabled);
                parent->setExpanded(true);
            }
            QTreeWidgetItem* const item = new QTreeWidgetItem(parent, {tr(e.label)});
            item->setData(0, Qt::UserRole, QString::fromLatin1(e.key));
            item->setData(0, Qt::UserRole + 1, e.inUse());
            showColour(item, InterfaceColours::get(e.key));
        }
    }
    connect(w.viewColours, &QTreeWidget::itemDoubleClicked, &dialog, [showColour, &dialog](QTreeWidgetItem* item) {
        if (item->data(0, Qt::UserRole).toString().isEmpty())
            return;
        QColor const chosen = ColourEditor::getColour(item->data(1, Qt::UserRole).value<QColor>(), &dialog, item->text(0));
        if (chosen.isValid())
            showColour(item, chosen);
    });
    w.coloursLayout->addRow(w.viewColours);
    w.usual = new QPushButton(tr("Restore the Usual Colours"), w.colours);
    w.usual->setObjectName(QStringLiteral("PrefColoursReset"));
    w.coloursLayout->addRow(w.usual);
    connect(w.usual, &QPushButton::clicked, &dialog, [showColour, &w] {
        for (int g = 0; g < w.viewColours->topLevelItemCount(); ++g)
            for (int i = 0; i < w.viewColours->topLevelItem(g)->childCount(); ++i) {
                QTreeWidgetItem* const item = w.viewColours->topLevelItem(g)->child(i);
                showColour(item, item->data(0, Qt::UserRole + 1).value<QColor>());
            }
    });
    connect(w.usual, &QPushButton::clicked, &dialog, [&w] {
        struct Usual {
            QPushButton* button;
            QColor colour;
        };
        for (Usual const& one : {Usual{w.backdrop, QColor(127, 127, 127)}, Usual{w.onionBefore, QColor(220, 60, 60)}, Usual{w.onionAfter, QColor(50, 160, 80)},
                                 Usual{w.borderColour, QColor(0x38, 0xa0, 0xb0)}, Usual{w.boneColour, QColor(90, 220, 140)}, Usual{w.boneSelected, QColor(Qt::white)}}) {
            one.button->setProperty("colour", one.colour);
            one.button->setStyleSheet(QStringLiteral("background-color: %1; border: 1px solid #202020; min-height: 16px; min-width: 60px;").arg(one.colour.name()));
        }
    });

    Q_UNUSED(s);
    Q_UNUSED(dialog);
}
