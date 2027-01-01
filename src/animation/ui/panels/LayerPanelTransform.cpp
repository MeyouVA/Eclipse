// Eclipse - the Layer Properties view: how a layer may be animated (separate or locked values, angle limits, pivots).
#include "animation/ui/panels/LayerPanel.h"
#include "actions/widgets/FlowRow.h"

#include "actions/widgets/FormGroups.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

#include "model/document/Commands.h"

void LayerPanel::buildTransformOptions()
{
    m_transformRow = new QWidget(this);
    m_transformRow->setObjectName(QStringLiteral("LayerTransformOptions"));
    QVBoxLayout* const column = new QVBoxLayout(m_transformRow);
    column->setContentsMargins(0, 0, 0, 0);
    auto check = [this, column](char const* name, QString const& text, QString const& tip) {
        QCheckBox* const box = new QCheckBox(text, m_transformRow);
        box->setObjectName(QLatin1String(name));
        box->setToolTip(tip);
        column->addWidget(box);
        return box;
    };
    m_separatePosition = check("LayerSeparatePosition", tr("Separate Position"),
                               tr("X, Y and Z each go their own way between keyframes. Off, the layer follows a path that control points can bend."));
    m_separateScale = check("LayerSeparateScale", tr("Separate Scale"),
                            tr("Width and height are scaled each on its own. Off (locked), they keep in proportion, and the layer cannot be skewed."));
    m_ignoreParentScale = check("LayerIgnoreParentScale", tr("Ignore Parent Scaling"),
                                tr("The layer moves and turns with what it is attached to, but is not scaled with it."));
    m_animatable = check("LayerAnimatable", tr("Animate Using Animation Tools"),
                         tr("Off, the Transform tool passes this layer by and moves the peg it is attached to instead."));
    FlowRow* const angles = new FlowRow;
    m_angleLimited = new QCheckBox(tr("Enable Min/Max Angle"), m_transformRow);
    m_angleLimited->setObjectName(QStringLiteral("LayerAngleLimited"));
    m_angleLimited->setToolTip(tr("The layer turns no further than these two angles."));
    m_minAngle = number(-3600.0, 3600.0, 1.0, 2);
    m_minAngle->setObjectName(QStringLiteral("LayerMinAngle"));
    m_minAngle->setToolTip(tr("Min Angle"));
    m_maxAngle = number(-3600.0, 3600.0, 1.0, 2);
    m_maxAngle->setObjectName(QStringLiteral("LayerMaxAngle"));
    m_maxAngle->setToolTip(tr("Max Angle"));
    angles->addWidget(m_angleLimited);
    angles->addWidget(m_minAngle, 1);
    angles->addWidget(new QLabel(tr("to"), m_transformRow));
    angles->addWidget(m_maxAngle, 1);
    column->addLayout(angles);
    m_embeddedPivot = new QComboBox(m_transformRow);
    m_embeddedPivot->setObjectName(QStringLiteral("LayerEmbeddedPivot"));
    m_embeddedPivot->addItems({tr("Don't Use Embedded Pivot"), tr("Apply Embedded Pivot on Drawing Layer"), tr("Apply Embedded Pivot on Parent Peg")});
    m_embeddedPivot->setToolTip(tr("Drawing Pivot: whether the pivots set on the drawings (Drawing Pivot tool) are used, by this layer or by the peg it is attached to."));
    m_embeddedPivot->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_embeddedPivot->setMinimumContentsLength(12);
    column->addWidget(m_embeddedPivot);
    m_cameraAlignment = new QComboBox(m_transformRow);
    m_cameraAlignment->setObjectName(QStringLiteral("LayerCameraAlignment"));
    m_cameraAlignment->addItems({tr("Camera Alignment: Normal"), tr("Face Camera"), tr("Pin To Camera (Overlay)"), tr("Project on Camera Plane")});
    m_cameraAlignment->setToolTip(tr("How the camera sees the layer and what is attached to it.\n"
                                     "Face Camera: however it is turned in space, it stays square to the camera.\n"
                                     "Pin To Camera: it moves, turns and zooms with the camera, so it holds still in the picture.\n"
                                     "Project on Camera Plane: its depth only sets what is in front; it is not made bigger or smaller by it."));
    m_cameraAlignment->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_cameraAlignment->setMinimumContentsLength(12);
    column->addWidget(m_cameraAlignment);
    // Glue: the crack at the joint filled (see Layer::glue).
    QHBoxLayout* const glue = new QHBoxLayout;
    m_glue = new QCheckBox(tr("Glue"), m_transformRow);
    m_glue->setObjectName(QStringLiteral("LayerGlue"));
    m_glue->setToolTip(tr("Glue: repairs the crack that opens at the joint when this piece turns away from the piece it hangs on.\n"
                          "Near its pivot, the piece is also drawn behind itself as it lies at the glue angle."));
    m_glueRadius = new QSpinBox(m_transformRow);
    m_glueRadius->setObjectName(QStringLiteral("LayerGlueRadius"));
    m_glueRadius->setRange(1, 2000);
    m_glueRadius->setToolTip(tr("Glue radius: how far from the pivot the crack is filled."));
    m_glueAngle = new QSpinBox(m_transformRow);
    m_glueAngle->setObjectName(QStringLiteral("LayerGlueAngle"));
    m_glueAngle->setRange(-360, 360);
    m_glueAngle->setSuffix(QStringLiteral("\u00b0"));
    m_glueAngle->setToolTip(tr("Glue angle: the angle at which this piece lies along the piece it hangs on (usually its rest angle, 0)."));
    glue->addWidget(m_glue);
    glue->addWidget(m_glueRadius, 1);
    glue->addWidget(m_glueAngle, 1);
    column->addLayout(glue);
    m_form->insertRow(FormGroups::rowOf(*m_form, m_headings[1]), tr("Transformation"), m_transformRow);

    auto flag = [this](QCheckBox* box, QString const& on, QString const& off, void (*set)(Layer&, bool)) {
        connect(box, &QCheckBox::toggled, this, [this, on, off, set](bool checked) {
            if (!m_refreshing)
                m_document->editLayers({m_layer}, checked ? on : off, [set, checked](Layer& l) { set(l, checked); });
        });
    };
    flag(m_separatePosition, tr("Separate Position"), tr("Path Position"), [](Layer& l, bool b) {
        l.separatePosition = b;
        if (b)
            for (Keyframe& k : l.keys)
                k.controls.clear(), k.controlsZ.clear();    // (no path: nothing to bend it)
    });
    flag(m_separateScale, tr("Separate Scale"), tr("Locked Scale"), [](Layer& l, bool b) {
        l.separateScale = b;
        if (!b)
            for (Keyframe& k : l.keys)
                k.pose.scaleY = k.pose.scaleX, k.pose.skew = 0.0;
    });
    flag(m_ignoreParentScale, tr("Ignore Parent Scaling"), tr("Follow Parent Scaling"), [](Layer& l, bool b) { l.ignoreParentScale = b; });
    flag(m_animatable, tr("Animate Using Animation Tools"), tr("Don't Animate Using Animation Tools"), [](Layer& l, bool b) { l.animatable = b; });
    auto limits = [this] {
        if (m_refreshing)
            return;
        bool const on = m_angleLimited->isChecked();
        double const low = m_minAngle->value(), high = m_maxAngle->value();
        m_document->editLayers({m_layer}, on ? tr("Enable Peg Min/Max Angle") : tr("Change Peg Min Angle Value"), [on, low, high](Layer& l) {
            l.angleLimited = on;
            l.minAngle = low;
            l.maxAngle = high;
        });
    };
    connect(m_angleLimited, &QCheckBox::toggled, this, limits);
    connect(m_minAngle, &QDoubleSpinBox::valueChanged, this, limits);
    connect(m_maxAngle, &QDoubleSpinBox::valueChanged, this, limits);
    connect(m_embeddedPivot, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (!m_refreshing)
            m_document->editLayers({m_layer}, tr("Change Drawing Pivot"), [index](Layer& l) { l.embeddedPivot = index; });
    });
    auto glued = [this] {
        if (m_refreshing)
            return;
        bool const on = m_glue->isChecked();
        int const radius = m_glueRadius->value(), angle = m_glueAngle->value();
        m_document->editLayers({m_layer}, on ? tr("Glue") : tr("Remove Glue"), [on, radius, angle](Layer& l) {
            l.glue = on;
            l.glueRadius = radius;
            l.glueAngle = angle;
        });
    };
    connect(m_glue, &QCheckBox::toggled, this, glued);
    connect(m_glueRadius, &QSpinBox::valueChanged, this, glued);
    connect(m_glueAngle, &QSpinBox::valueChanged, this, glued);
    connect(m_cameraAlignment, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (!m_refreshing)
            m_document->editLayers({m_layer}, tr("Change Camera Alignment"), [index](Layer& l) { l.cameraAlignment = index; });
    });
}

void LayerPanel::refreshTransformOptions(Layer const& layer)
{
    bool const moves = layer.kind == Layer::DrawingLayer || layer.kind == Layer::Peg || layer.kind == Layer::Bone || layer.kind == Layer::Quadmap;
    m_form->setRowVisible(m_transformRow, moves);
    m_separatePosition->setChecked(layer.separatePosition);
    m_separateScale->setChecked(layer.separateScale);
    m_ignoreParentScale->setChecked(layer.ignoreParentScale);
    m_animatable->setChecked(layer.animatable);
    m_animatable->setVisible(layer.holdsDrawings());
    m_angleLimited->setChecked(layer.angleLimited);
    m_minAngle->setValue(layer.minAngle);
    m_maxAngle->setValue(layer.maxAngle);
    m_minAngle->setEnabled(layer.angleLimited);
    m_maxAngle->setEnabled(layer.angleLimited);
    m_embeddedPivot->setCurrentIndex(std::clamp(layer.embeddedPivot, 0, 2));
    // (A peg takes a drawing's pivot from a layer attached to it, as that layer says.)
    m_embeddedPivot->setVisible(layer.holdsDrawings());
    m_cameraAlignment->setCurrentIndex(std::clamp(layer.cameraAlignment, 0, int(Layer::AlignmentCount) - 1));
    m_glue->setChecked(layer.glue);
    m_glueRadius->setValue(layer.glueRadius);
    m_glueAngle->setValue(int(std::lround(layer.glueAngle)));
    m_glueRadius->setEnabled(layer.glue);
    m_glueAngle->setEnabled(layer.glue);
    for (QWidget* w : {static_cast<QWidget*>(m_glue), static_cast<QWidget*>(m_glueRadius), static_cast<QWidget*>(m_glueAngle)})
        w->setVisible(layer.holdsDrawings());
    m_scaleY->setEnabled(layer.separateScale && !m_scaleY->property("driven").toBool());
    if (m_skew)
        m_skew->setEnabled(layer.separateScale && !m_skew->property("driven").toBool());
}
