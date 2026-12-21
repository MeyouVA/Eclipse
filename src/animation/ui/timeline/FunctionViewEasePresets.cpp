// Eclipse - session presets for the ease of a selected Position X segment.
#include "animation/ui/timeline/FunctionView.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include "animation/ui/views/EaseEditors.h"
#include "model/document/Commands.h"

namespace {

constexpr int kChannel = Driver::X;
constexpr int kPresetLimit = 12;

struct Segment {
    int layer = -1;
    int id = 0;
    int from = 0;
    int to = 0;
    double span = 0.0;
    double distance = 0.0;
    bool adjoiningCurveWouldChange = false;
};

bool finite(QPointF point)
{
    return std::isfinite(point.x()) && std::isfinite(point.y());
}

bool sameEase(ValueCurve const& a, ValueCurve const& b)
{
    // Recomputing ratios after scaling a handle can round in the last few bits.
    auto samePoint = [](QPointF p, QPointF q) {
        return std::abs(p.x() - q.x()) <= 1e-14 && std::abs(p.y() - q.y()) <= 1e-14;
    };
    return a.after == b.after && (a.after == ValueCurve::Straight || (samePoint(a.in, b.in) && samePoint(a.out, b.out)));
}

std::optional<ValueCurve> normalisedEase(Layer const& layer, Segment const& segment)
{
    ValueCurve const* const outgoing = layer.keys[segment.from].curveOf(kChannel);
    ValueCurve ease;
    ease.value = kChannel;
    ease.after = outgoing ? outgoing->after : ValueCurve::Curved;
    if (ease.after == ValueCurve::Straight) {
        ease.out = QPointF(1.0 / 3.0, 1.0 / 3.0);
        ease.in = -ease.out;
        return ease;
    }
    if (ease.after != ValueCurve::Curved)
        return {};
    QPointF out, in;
    layer.segmentHandles(kChannel, segment.from, segment.to, out, in);
    if (!finite(out) || !finite(in))
        return {};
    ease.out = QPointF(std::clamp(out.x() / segment.span, 0.0, 1.0), out.y() / segment.distance);
    ease.in = QPointF(std::clamp(in.x() / segment.span, -1.0, 0.0), in.y() / segment.distance);
    // Bounds of the same normalized chart used by the existing Ease editor.
    if (!finite(ease.out) || !finite(ease.in) || ease.out.y() < -2.0 || ease.out.y() > 3.0 || ease.in.y() < -3.0 || ease.in.y() > 2.0)
        return {};
    return ease;
}

QLabel* label(QString const& text, QWidget* parent)
{
    QLabel* const result = new QLabel(text, parent);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    return result;
}

}  // namespace

void FunctionView::setEasePresetEditBlocker(std::function<QString()> blocker)
{
    m_easePresetEditBlocker = std::move(blocker);
}

void FunctionView::onActionEasePresets()
{
    auto selectedSegment = [this](QString& why) -> std::optional<Segment> {
        QVector<FunctionPoint> const points = m_graph->selection();
        Scene const& scene = m_document->scene();
        if (points.size() != 2 || m_graph->handleSelected() || points[0].value != kChannel || points[1].value != kChannel
            || points[0].layer != points[1].layer || points[0].layer < 0 || points[0].layer >= scene.layers.size()
            || !m_graph->isShown(Timeline::PosX) || !m_graph->layersDrawn().contains(points[0].layer)) {
            why = tr("Ctrl-click two adjacent Position X key points on the same drawing layer or peg.");
            return {};
        }
        int const row = points[0].layer;
        Layer const& layer = scene.layers[row];
        if ((layer.kind != Layer::DrawingLayer && layer.kind != Layer::Peg) || layer.symbolId || layer.cloneGroup || layer.syncGroup
            || layer.constraint.kind != Constraint::None || layer.loopType != Layer::LoopNone || layer.linkOf(kChannel)
            || m_graph->driven(row, kChannel)) {
            why = tr("These keys are not an independent Position X curve on a drawing layer or peg.");
            return {};
        }
        int const first = std::min(points[0].frame, points[1].frame), last = std::max(points[0].frame, points[1].frame);
        int const from = layer.keyIndex(first), to = layer.keyIndex(last);
        QVector<int> const through = layer.keysOf(kChannel);
        int const at = int(through.indexOf(from));
        if (from < 0 || to < 0 || at < 0 || at + 1 >= through.size() || through[at + 1] != to
            || !layer.keys[from].sets(Keyframe::PartX) || !layer.keys[to].sets(Keyframe::PartX)) {
            why = tr("Select adjacent authored Position X keys, without skipping another Position X key.");
            return {};
        }
        Keyframe const& a = layer.keys[from];
        Keyframe const& b = layer.keys[to];
        double const span = double(last) - double(first), distance = b.pose.x - a.pose.x;
        ValueCurve const* const ac = a.curveOf(kChannel);
        ValueCurve const* const bc = b.curveOf(kChannel);
        if (!a.tween || (ac && ac->after == ValueCurve::Held) || span < 2.0 || !std::isfinite(distance)
            || std::abs(distance) < 1e-12) {
            why = tr("The segment must move between its keys and have at least one in-between frame. Held segments are not supported.");
            return {};
        }
        if (std::any_of(layer.keys.cbegin(), layer.keys.cend(), [](Keyframe const& key) { return !key.controls.isEmpty(); })) {
            why = tr("Position X ease presets do not change motion paths.");
            return {};
        }
        // Materializing the first authored handle on an adjacent implicit segment would change its evaluator.
        bool const adjoining = (at > 0 && !ac && !layer.keys[through[at - 1]].curveOf(kChannel))
                           || (at + 2 < through.size() && !bc && !layer.keys[through[at + 2]].curveOf(kChannel));
        return Segment{row, layer.id, from, to, span, distance, adjoining};
    };

    QString why;
    std::optional<Segment> const chosen = selectedSegment(why);
    QVector<FunctionPoint> const savedSelection = m_graph->selection();
    std::optional<ValueCurve> current;
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("PositionXEasePresetsDialog"));
    dialog.setWindowTitle(tr("Position X Ease Presets"));
    auto* const layout = new QVBoxLayout(&dialog);
    if (chosen) {
        Layer const& layer = m_document->scene().layers[chosen->layer];
        current = normalisedEase(layer, *chosen);
        // Layer order distinguishes duplicate names. The frames use the Function view's one-based convention.
        auto* const target = label(tr("Layer %1: %2\nPosition X, frames %3 to %4")
                                       .arg(QLocale().toString(chosen->layer + 1), layer.name,
                                            QLocale().toString(layer.keys[chosen->from].frame + 1), QLocale().toString(layer.keys[chosen->to].frame + 1)), &dialog);
        target->setObjectName(QStringLiteral("PositionXEaseTarget"));
        layout->addWidget(target);
    }
    layout->addWidget(label(tr("Presets keep the shape, not the original frames or positions. They stay in this Animation window until it is closed."), &dialog));

    auto* const form = new QFormLayout;
    QString const currentLabel = tr("Current segment");
    auto* const presets = new QComboBox(&dialog);
    presets->setObjectName(QStringLiteral("PositionXEaseLibrary"));
    presets->setAccessibleName(tr("Ease preset"));
    presets->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    presets->setMinimumContentsLength(16);
    auto* const remove = new QPushButton(tr("Remove Preset"), &dialog);
    remove->setObjectName(QStringLiteral("PositionXEaseRemove"));
    auto* const browseRow = new QHBoxLayout;
    browseRow->addWidget(presets, 1);
    browseRow->addWidget(remove);
    form->addRow(tr("Preview"), browseRow);
    layout->addLayout(form);
    auto* const preview = new EaseCurveEdit(&dialog);
    preview->setObjectName(QStringLiteral("PositionXEasePreview"));
    preview->setAccessibleName(tr("Ease shape preview"));
    preview->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto previewPolicy = preview->sizePolicy();
    previewPolicy.setRetainSizeWhenHidden(true);
    preview->setSizePolicy(previewPolicy);
    layout->addWidget(preview, 1);
    auto* const name = new QLineEdit(&dialog);
    name->setObjectName(QStringLiteral("PositionXEaseName"));
    name->setAccessibleName(tr("New preset name"));
    name->setPlaceholderText(tr("New preset name"));
    name->setMaxLength(48);
    auto* const capture = new QPushButton(tr("Capture Current Ease"), &dialog);
    capture->setObjectName(QStringLiteral("PositionXEaseCapture"));
    auto* const createRow = new QHBoxLayout;
    createRow->addWidget(name, 1);
    createRow->addWidget(capture);
    layout->addLayout(createRow);
    auto* const status = label({}, &dialog);
    status->setObjectName(QStringLiteral("PositionXEaseStatus"));
    layout->addWidget(status);

    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Close, &dialog);
    auto* const apply = footer->button(QDialogButtonBox::Apply);
    apply->setObjectName(QStringLiteral("PositionXEaseApply"));
    footer->button(QDialogButtonBox::Close)->setDefault(true);
    layout->addWidget(footer);
    connect(footer, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool stale = false;
    auto valid = [&] { return !stale && m_graph->selection() == savedSelection && !m_graph->handleSelected(); };
    auto selectedPreset = [&] { return presets->currentIndex() - 1; };
    auto liveTarget = [&]() -> std::optional<Segment> {
        if (!chosen || !valid())
            return {};
        QString liveReason;
        auto const live = selectedSegment(liveReason);
        return live && live->id == chosen->id && live->from == chosen->from && live->to == chosen->to ? live : std::nullopt;
    };
    auto targetBlock = [&](Segment const& segment, ValueCurve const& ease) -> QString {
        if (m_easePresetEditBlocker) {
            QString const blocked = m_easePresetEditBlocker();
            if (!blocked.isEmpty())
                return blocked;
        } else {
            return tr("No editable Animation window is active.");
        }
        Scene const& scene = m_document->scene();
        for (int row = segment.layer, visited = 0; row >= 0 && visited < scene.layers.size(); row = scene.parentIndex(row), ++visited)
            if (scene.layers[row].locked)
                return tr("Unlock the layer and its parent groups before applying an ease preset.");
        if (current && sameEase(*current, ease))
            return tr("The selected segment already has this ease.");
        if (segment.adjoiningCurveWouldChange)
            return tr("This would also change a neighboring implicit Position X segment. Use a pair whose neighboring curves are already shaped.");
        return {};
    };
    auto refresh = [&] {
        int const row = selectedPreset();
        bool const saved = row >= 0 && row < m_easePresets.size();
        std::optional<ValueCurve> const shown = saved ? std::optional<ValueCurve>(m_easePresets[row].second) : current;
        preview->setVisible(shown.has_value());
        if (shown) {
            QPointF const arrive = QPointF(1.0, 1.0) + shown->in;
            preview->setHandles(shown->out, arrive);
            QString const help = tr("Normalized handles, time and progress: out (%1%, %2%), in (%3%, %4%).")
                                     .arg(QLocale().toString(shown->out.x() * 100.0, 'g', 5), QLocale().toString(shown->out.y() * 100.0, 'g', 5),
                                          QLocale().toString(arrive.x() * 100.0, 'g', 5), QLocale().toString(arrive.y() * 100.0, 'g', 5));
            preview->setAccessibleDescription(help);
            preview->setToolTip(help);
        }
        auto const target = liveTarget();
        QString const newName = name->text().trimmed();
        bool const duplicate = newName.compare(currentLabel, Qt::CaseInsensitive) == 0 || std::any_of(m_easePresets.cbegin(), m_easePresets.cend(), [&](auto const& preset) {
            return preset.first.compare(newName, Qt::CaseInsensitive) == 0;
        });
        QString const refusal = saved && target ? targetBlock(*target, m_easePresets[row].second) : QString();
        name->setEnabled(target && current && m_easePresets.size() < kPresetLimit);
        capture->setEnabled(name->isEnabled() && !newName.isEmpty() && !duplicate);
        remove->setEnabled(saved);
        apply->setEnabled(saved && target && refusal.isEmpty());
        QString text;
        if (stale)
            text = tr("The scene or selection changed. Close this window and select the keys again.");
        else if (!target)
            text = why;
        else if (duplicate)
            text = tr("This name is already used in the preset list.");
        else if (!refusal.isEmpty())
            text = refusal;
        else if (!current)
            text = tr("The current ease is outside the supported preview range and cannot be captured.");
        else if (m_easePresets.size() >= kPresetLimit)
            text = tr("There are 12 presets in this window. Remove one to capture another.");
        else if (!saved)
            text = tr("Name the current ease to capture it, or choose a saved preset to apply.");
        else
            text = tr("Apply reshapes this segment without moving either key. The edited handles become corners so neighboring curves stay unchanged.");
        status->setText(text);
    };
    auto repopulate = [&](int index) {
        QSignalBlocker const blocker(presets);
        presets->clear();
        presets->addItem(currentLabel);
        for (auto const& preset : std::as_const(m_easePresets))
            presets->addItem(preset.first);
        presets->setCurrentIndex(index);
        refresh();
    };
    auto invalidate = [&] {
        stale = true;
        refresh();
    };
    connect(m_document, &Document::changed, &dialog, invalidate);
    connect(m_document, &Document::resetDone, &dialog, invalidate);
    connect(m_graph, &FunctionGraph::selectionChanged, &dialog, [&] {
        if (!valid())
            invalidate();
    });
    connect(presets, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(name, &QLineEdit::textChanged, &dialog, refresh);
    connect(capture, &QPushButton::clicked, &dialog, [&] {
        refresh();
        if (!capture->isEnabled() || !current)
            return;
        m_easePresets.push_back({name->text().trimmed(), *current});
        name->clear();
        repopulate(int(m_easePresets.size()));
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        int const row = selectedPreset();
        if (row < 0 || row >= m_easePresets.size())
            return;
        m_easePresets.removeAt(row);
        repopulate(0);
    });
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        auto const target = liveTarget();
        int const row = selectedPreset();
        if (!target || row < 0 || row >= m_easePresets.size() || !targetBlock(*target, m_easePresets[row].second).isEmpty()) {
            refresh();
            return;
        }
        ValueCurve const& ease = m_easePresets[row].second;
        Layer const& layer = m_document->scene().layers[target->layer];
        ValueCurve a = layer.curveAt(kChannel, target->from), b = layer.curveAt(kChannel, target->to);
        auto scale = [&](QPointF offset) { return QPointF(offset.x() * target->span, offset.y() * target->distance); };
        a.out = scale(ease.out);
        a.after = ease.after;
        b.in = scale(ease.in);
        // Opposite handles still govern the adjoining curves. Don't rotate them with these two handles.
        a.corner = b.corner = true;
        if (!finite(a.out) || !finite(b.in) || !finite(a.in) || !finite(b.out) || a.in.x() > 0.0 || b.out.x() < 0.0
            || !std::isfinite(layer.keys[target->from].pose.x + a.out.y()) || !std::isfinite(layer.keys[target->to].pose.x + b.in.y())) {
            status->setText(tr("This shape cannot be applied without changing the adjoining handles."));
            return;
        }
        m_document->setValueCurves(target->layer, {{layer.keys[target->from].frame, a}, {layer.keys[target->to].frame, b}}, tr("Apply Position X Ease Preset"));
        dialog.accept();
    });

    repopulate(0);
    dialog.resize(410, 372);
    presets->setFocus(Qt::OtherFocusReason);
    dialog.exec();
}