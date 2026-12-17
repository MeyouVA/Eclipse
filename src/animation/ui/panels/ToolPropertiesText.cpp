// Eclipse - Tool Properties: what the Text tool writes in - font, size, how the lines stand.
#include "animation/ui/panels/ToolProperties.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

#include "canvas/Canvas.h"

void ToolProperties::addTextRows()
{
    m_textOptions = new QWidget(this);
    QFormLayout* const options = new QFormLayout(m_textOptions);
    options->setContentsMargins(0, 0, 0, 0);
    options->setRowWrapPolicy(QFormLayout::WrapLongRows);
    options->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    QFontComboBox* const family = new QFontComboBox(m_textOptions);
    // A long font name must not make the entire form wider than its view.
    family->setSizePolicy(QSizePolicy::Ignored, family->sizePolicy().verticalPolicy());
    family->setMinimumWidth(70);
    family->setObjectName(QStringLiteral("TextFont"));
    QSpinBox* const size = new QSpinBox(m_textOptions);
    size->setObjectName(QStringLiteral("TextSize"));
    size->setRange(4, 2000);
    size->setValue(72);
    QCheckBox* const bold = new QCheckBox(tr("Bold"), m_textOptions);
    bold->setObjectName(QStringLiteral("TextBold"));
    QCheckBox* const italic = new QCheckBox(tr("Italic"), m_textOptions);
    italic->setObjectName(QStringLiteral("TextItalic"));
    auto apply = [this, family, size, bold, italic] {
        QFont font = family->currentFont();
        family->setToolTip(font.family());
        font.setPixelSize(size->value());
        font.setBold(bold->isChecked());
        font.setItalic(italic->isChecked());
        m_canvas->setTextFont(font);
    };
    connect(family, &QFontComboBox::currentFontChanged, this, apply);
    connect(size, &QSpinBox::valueChanged, this, apply);
    connect(bold, &QCheckBox::toggled, this, apply);
    connect(italic, &QCheckBox::toggled, this, apply);
    apply();
    // Words taken up again with the Text tool: their font is the one shown, to change it from.
    connect(m_canvas, &Canvas::textFontPicked, this, [family, size, bold, italic](QFont const& font) {
        family->setCurrentFont(QFont(font.family()));
        size->setValue(font.pixelSize());
        bold->setChecked(font.bold());
        italic->setChecked(font.italic());
    });
    QVBoxLayout* const style = new QVBoxLayout;
    style->setSpacing(2);
    style->addWidget(bold);
    style->addWidget(italic);
    // Give the family selector the whole row, keeping its name and drop-down visible at narrow widths.
    QLabel* const fontLabel = new QLabel(tr("Font"), m_textOptions);
    fontLabel->setWordWrap(true);
    fontLabel->setBuddy(family);
    options->addRow(fontLabel);
    options->addRow(family);
    options->addRow(tr("Size"), size);
    options->addRow(tr("Style"), style);
    // How the lines stand, and how far apart.
    QComboBox* const align = new QComboBox(m_textOptions);
    align->setObjectName(QStringLiteral("TextAlign"));
    align->addItems({tr("Left"), tr("Centre"), tr("Right"), tr("Justify")});
    align->setToolTip(tr("Whether each line of words starts where you clicked, is centred on it, or ends there.\nIn the entry, Shift+Enter starts a new line."));
    QSpinBox* const spacing = new QSpinBox(m_textOptions);
    spacing->setObjectName(QStringLiteral("TextLineSpacing"));
    spacing->setRange(20, 1000);
    spacing->setValue(100);
    spacing->setSuffix(QStringLiteral(" %"));
    spacing->setToolTip(tr("How far apart the lines of words are: 100 % is what the font gives."));
    connect(align, &QComboBox::currentIndexChanged, this, [this](int index) { m_canvas->setTextAlign(index); });
    connect(spacing, &QSpinBox::valueChanged, this, [this](int percent) { m_canvas->setTextLineSpacing(percent); });
    QSpinBox* const kerning = new QSpinBox(m_textOptions);
    kerning->setObjectName(QStringLiteral("TextKerning"));
    kerning->setRange(50, 400);
    kerning->setValue(100);
    kerning->setSuffix(QStringLiteral(" %"));
    kerning->setToolTip(tr("How far apart the letters stand: 100 % is what the font gives."));
    connect(kerning, &QSpinBox::valueChanged, this, [this](int percent) { m_canvas->setTextKerning(percent); });
    connect(m_canvas, &Canvas::textLayoutPicked, this, [align, spacing, kerning](int a, int percent, int letters) {
        align->setCurrentIndex(a);
        spacing->setValue(percent);
        kerning->setValue(letters);
    });
    QSpinBox* const indent = new QSpinBox(m_textOptions);
    indent->setObjectName(QStringLiteral("TextIndent"));
    indent->setRange(-2000, 2000);
    indent->setToolTip(tr("Indent: how far in the first line starts, in units of the scene (left and justified text)."));
    connect(indent, &QSpinBox::valueChanged, this, [this](int units) { m_canvas->setTextIndent(units); });
    connect(m_canvas, &Canvas::textIndentPicked, indent, &QSpinBox::setValue);
    options->addRow(tr("Alignment"), align);
    options->addRow(tr("Line spacing"), spacing);
    options->addRow(tr("Letter spacing"), kerning);
    options->addRow(tr("Indent"), indent);
    // Let labels wrap rather than force a horizontal scrollbar on a very narrow panel.
    for (int row = 0; row < options->rowCount(); ++row) {
        auto* const item = options->itemAt(row, QFormLayout::LabelRole);
        if (auto* const label = item ? qobject_cast<QLabel*>(item->widget()) : nullptr)
            label->setWordWrap(true);
    }
    m_form->addRow(m_textOptions);
}
