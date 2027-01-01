// Eclipse - the Reactions view: a reaction recorded by posing, and the list of those the scene has.
#include "animation/ui/views/ReactionsView.h"

#include "actions/manager/ActionManager.h"
#include "actions/widgets/ElidedLabel.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/timeline/Timeline.h"
#include "model/document/Commands.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTreeWidget>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace {

enum { LayerRole = Qt::UserRole, ReactionRole, StopRole };

QString number(double v)
{
    return QLocale().toString(std::abs(v) < 0.005 ? 0.0 : v, 'f', std::abs(v - std::round(v)) < 0.005 ? 0 : 2);
}

// (The bones come after the values in the list of what to react to.)
constexpr int kFirstBone = 1000;

QString leadName(Reaction const& r) { return r.bone >= 0 ? ReactionsView::tr("Bone %1").arg(r.bone + 1) : LayerPanel::valueName(r.value); }

QString valueText(Reaction const& r, double v)
{
    if (r.bone < 0 && r.value == Driver::Opacity)
        return QStringLiteral("%1%").arg(number(v * 100.0));
    return r.bone >= 0 || r.value == Driver::Angle || r.value == Driver::Skew ? number(v) + QChar(0x00b0) : number(v);
}

// How it goes, where that is not simply at once and in proportion.
QString timingText(Reaction const& r)
{
    QStringList parts;
    if (r.ease == Reaction::Smooth)
        parts << ReactionsView::tr("smooth");
    if (r.lag > 0)
        parts << (r.lag == 1 ? ReactionsView::tr("1 frame behind") : ReactionsView::tr("%1 frames behind").arg(r.lag));
    if (r.lag > 0 && r.swing > 0.0)
        parts << ReactionsView::tr("swings %1%").arg(number(r.swing * 100.0));
    return parts.join(QStringLiteral(", "));
}

// What a change does, in words: only the values it touches.
QString changeText(Pose const& change)
{
    struct Name {
        double Pose::* field;
        char const* text;
    };
    static Name const kNames[] = {
        {&Pose::x, QT_TRANSLATE_NOOP("ReactionsView", "X")}, {&Pose::y, QT_TRANSLATE_NOOP("ReactionsView", "Y")},
        {&Pose::z, QT_TRANSLATE_NOOP("ReactionsView", "Z")}, {&Pose::rotation, QT_TRANSLATE_NOOP("ReactionsView", "Angle")},
        {&Pose::skew, QT_TRANSLATE_NOOP("ReactionsView", "Skew")}, {&Pose::rotX, QT_TRANSLATE_NOOP("ReactionsView", "Turn X")},
        {&Pose::rotY, QT_TRANSLATE_NOOP("ReactionsView", "Turn Y")}, {&Pose::scaleX, QT_TRANSLATE_NOOP("ReactionsView", "Scale X")},
        {&Pose::scaleY, QT_TRANSLATE_NOOP("ReactionsView", "Scale Y")}, {&Pose::opacity, QT_TRANSLATE_NOOP("ReactionsView", "Opacity")}};
    QStringList parts;
    for (Name const& n : kNames) {
        double const v = change.*(n.field);
        QString const name = ReactionsView::tr(n.text);
        if (Reaction::multiplies(n.field)) {
            if (std::abs(v - 1.0) > 5e-4)
                parts << name + QStringLiteral(" ") + QChar(0x00d7) + QLocale().toString(v, 'f', 2);
        } else if (std::abs(v) > 5e-3) {
            parts << name + (v > 0.0 ? QStringLiteral(" +") : QStringLiteral(" ")) + number(v);
        }
    }
    for (int b = 0; b < change.bend.size(); ++b)
        if (std::abs(change.bend[b]) > 5e-3)
            parts << ReactionsView::tr("Bone %1").arg(b + 1) + (change.bend[b] > 0.0 ? QStringLiteral(" +") : QStringLiteral(" ")) + number(change.bend[b]) + QChar(0x00b0);
    auto const moves = [](QVector<QPointF> const& points) {
        return std::any_of(points.cbegin(), points.cend(), [](QPointF p) { return std::hypot(p.x(), p.y()) > 5e-3; });
    };
    if (moves(change.warp))
        parts << ReactionsView::tr("Curve reshaped");
    if (moves(change.handles))
        parts << ReactionsView::tr("Deformation points moved");
    return parts.isEmpty() ? ReactionsView::tr("as it was") : parts.join(QStringLiteral(", "));
}

}

ReactionsView::ReactionsView(Document* document, Timeline* timeline, ActionManager* actions, QWidget* parent)
    : QWidget(parent), m_document(document), m_timeline(timeline), m_actions(actions)
{
    setObjectName(QStringLiteral("ReactionsView"));
    m_source = new ElidedLabel(this);
    m_source->setObjectName(QStringLiteral("ReactionSource"));
    m_value = new QComboBox(this);
    m_value->setObjectName(QStringLiteral("ReactionValue"));
    m_value->setToolTip(tr("What of the current layer is reacted to"));
    m_value->setAccessibleName(tr("Value reacted to"));
    for (int v : {int(Driver::Angle), int(Driver::X), int(Driver::Y), int(Driver::ScaleX), int(Driver::ScaleY), int(Driver::Skew), int(Driver::Z), int(Driver::Opacity)})
        m_value->addItem(LayerPanel::valueName(v), v);
    m_state = new QLabel(this);
    m_state->setObjectName(QStringLiteral("ReactionState"));
    m_state->setWordWrap(true);
    m_record = new QPushButton(this);
    m_record->setObjectName(QStringLiteral("ReactionRecord"));
    m_cancel = new QPushButton(tr("Cancel"), this);
    m_cancel->setObjectName(QStringLiteral("ReactionCancel"));
    m_cancel->setToolTip(tr("Put the poses back and keep nothing"));
    m_remove = new QPushButton(tr("Remove"), this);
    m_remove->setObjectName(QStringLiteral("ReactionRemove"));
    m_remove->setToolTip(tr("Remove the reaction picked in the list"));
    m_list = new QTreeWidget(this);
    m_list->setObjectName(QStringLiteral("ReactionList"));
    m_list->setAccessibleName(tr("Reactions in the scene"));
    m_list->setColumnCount(2);
    m_list->setHeaderLabels({tr("When"), tr("Then")});
    m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_list->setUniformRowHeights(true);
    m_ease = new QComboBox(this);
    m_ease->setObjectName(QStringLiteral("ReactionEase"));
    m_ease->addItems({tr("Straight"), tr("Smooth")});
    m_ease->setAccessibleName(tr("Between places"));
    m_ease->setToolTip(tr("How the picked reaction goes from one of its places to the next: in step with the layer it follows, or easing through them"));
    m_lag = new QSpinBox(this);
    m_lag->setObjectName(QStringLiteral("ReactionLag"));
    m_lag->setRange(0, Reaction::kMostLag);
    m_lag->setSpecialValueText(tr("No lag"));
    m_lag->setPrefix(tr("Lag "));
    m_lag->setAccessibleName(tr("Lag in frames"));
    m_lag->setKeyboardTracking(false);
    m_lag->setToolTip(tr("How many frames the picked reaction takes to catch up with the layer it follows"));
    m_swing = new QSpinBox(this);
    m_swing->setObjectName(QStringLiteral("ReactionSwing"));
    m_swing->setRange(0, int(std::lround(Reaction::kMostSwing * 100.0)));
    m_swing->setSingleStep(5);
    m_swing->setSpecialValueText(tr("No swing"));
    m_swing->setPrefix(tr("Swing "));
    m_swing->setSuffix(QStringLiteral("%"));
    m_swing->setAccessibleName(tr("Swing in percent"));
    m_swing->setKeyboardTracking(false);
    m_swing->setToolTip(tr("How far it swings past before it settles. It needs some lag to swing"));

    auto* const when = new QHBoxLayout;
    when->addWidget(m_source, 1);
    when->addWidget(m_value);
    auto* const buttons = new QHBoxLayout;
    buttons->addWidget(m_record, 1);
    buttons->addWidget(m_cancel);
    auto* const timing = new QHBoxLayout;
    for (QWidget* const field : {static_cast<QWidget*>(m_ease), static_cast<QWidget*>(m_lag), static_cast<QWidget*>(m_swing)})
        timing->addWidget(field, 1);
    auto* const below = new QHBoxLayout;
    below->addStretch(1);
    below->addWidget(m_remove);
    auto* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addLayout(when);
    layout->addWidget(m_state);
    layout->addLayout(buttons);
    layout->addWidget(m_list, 1);
    layout->addLayout(timing);
    layout->addLayout(below);

    actions->registerResponder(QStringLiteral("reactionsView"), this);
    connect(m_record, &QPushButton::clicked, this, [this] { onActionRecordReaction(!recording()); });
    connect(m_cancel, &QPushButton::clicked, this, &ReactionsView::onActionCancelReaction);
    connect(m_remove, &QPushButton::clicked, this, &ReactionsView::onActionRemoveReaction);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &ReactionsView::refreshState);
    connect(m_ease, &QComboBox::activated, this, &ReactionsView::setTiming);
    connect(m_lag, &QSpinBox::valueChanged, this, &ReactionsView::setTiming);
    connect(m_swing, &QSpinBox::valueChanged, this, &ReactionsView::setTiming);
    connect(m_list, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        int const layer = m_document->scene().layerIndex(item->data(0, LayerRole).toInt());
        if (layer >= 0)
            m_timeline->setCurrentCell(layer, m_timeline->currentFrame());
    });
    connect(m_value, &QComboBox::activated, this, [this] {
        m_note.clear();
        refreshState();
    });
    connect(m_timeline, &Timeline::currentCellChanged, this, [this] {
        if (!recording())
            m_note.clear();
        refreshState();
    });
    connect(m_document, &Document::changed, this, &ReactionsView::refresh);
    connect(m_document, &Document::resetDone, this, [this] { drop({}); });
    connect(m_document, &Document::levelChanged, this, [this] { drop(tr("Recording stopped: another scene is being worked on.")); });
    connect(m_document->undoStack(), &QUndoStack::indexChanged, this, [this](int index) {
        if (!m_working && m_recording && index < m_recording->undoIndex)
            drop(tr("Recording stopped: undone past where it began."));
    });
    refresh();
}

void ReactionsView::onActionRecordReaction(bool on)
{
    if (on == recording())
        return;
    m_note.clear();
    Scene const& scene = m_document->scene();
    if (on) {
        int const layer = m_timeline->currentLayer(), frame = m_timeline->currentFrame();
        if (layer < 0 || layer >= scene.layers.size() || !m_timeline->hasParameters(layer)) {
            say(tr("Pick the layer to react to first."));
            return;
        }
        Reaction lead;
        lead.source = scene.layers[layer].id;
        if (int const picked = m_value->currentData().toInt(); picked >= kFirstBone)
            lead.bone = picked - kFirstBone;
        else
            lead.value = picked;
        lead.rest = lead.read(scene.poseOf(layer, frame));
        m_recording = Recording{scene, lead, m_document->undoStack()->index()};
        emit wanted();
        refreshState();
        return;
    }
    QString refused;
    {
        QScopedValueRollback<bool> const own(m_working, true);
        refused = m_document->recordReaction(m_recording->before, m_recording->lead, m_timeline->currentFrame());
    }
    // (Refused: the recording goes on, for what is missing to be done.)
    Reaction const lead = m_recording->lead;
    if (refused.isEmpty())
        m_recording.reset();
    else
        m_note = refused;
    refresh();
    if (refused.isEmpty())
        pickReaction(lead);
}

void ReactionsView::onActionCancelReaction()
{
    if (!recording())
        return;
    Scene const before = m_recording->before;
    m_recording.reset();
    m_note.clear();
    m_document->cancelReaction(before);
    refresh();
}

void ReactionsView::onActionRemoveReaction()
{
    QTreeWidgetItem const* const item = picked();
    if (recording() || !item)
        return;
    m_document->removeReaction(m_document->scene().layerIndex(item->data(0, LayerRole).toInt()), item->data(0, ReactionRole).toInt(), item->data(0, StopRole).toInt());
}

QTreeWidgetItem const* ReactionsView::picked() const
{
    QTreeWidgetItem const* const item = m_list->currentItem();
    return item && item->isSelected() && item->data(0, LayerRole).isValid() ? item : nullptr;
}

void ReactionsView::pickReaction(Reaction const& lead)
{
    Scene const& scene = m_document->scene();
    for (QTreeWidgetItemIterator it(m_list); *it; ++it) {
        int const layer = (*it)->data(0, LayerRole).isValid() ? scene.layerIndex((*it)->data(0, LayerRole).toInt()) : -1;
        if (layer >= 0 && scene.layers[layer].reactions.value((*it)->data(0, ReactionRole).toInt()).sameLead(lead)) {
            m_list->setCurrentItem(*it);
            return;
        }
    }
}

void ReactionsView::refreshTiming()
{
    QTreeWidgetItem const* const item = recording() ? nullptr : picked();
    Scene const& scene = m_document->scene();
    int const layer = item ? scene.layerIndex(item->data(0, LayerRole).toInt()) : -1;
    Reaction const r = layer >= 0 ? scene.layers[layer].reactions.value(item->data(0, ReactionRole).toInt()) : Reaction();
    QSignalBlocker const quiet[] = {QSignalBlocker(m_ease), QSignalBlocker(m_lag), QSignalBlocker(m_swing)};
    m_ease->setCurrentIndex(r.ease);
    m_lag->setValue(r.lag);
    m_swing->setValue(int(std::lround(r.swing * 100.0)));
    m_ease->setEnabled(layer >= 0);
    m_lag->setEnabled(layer >= 0);
    m_swing->setEnabled(layer >= 0 && r.lag > 0);
}

void ReactionsView::setTiming()
{
    if (QTreeWidgetItem const* const item = recording() ? nullptr : picked())
        m_document->setReactionTiming(m_document->scene().layerIndex(item->data(0, LayerRole).toInt()), item->data(0, ReactionRole).toInt(),
                                      m_ease->currentIndex(), m_lag->value(), m_swing->value() / 100.0);
}

void ReactionsView::drop(QString const& why)
{
    if (!recording())
        return;
    m_recording.reset();
    say(why);
}

void ReactionsView::say(QString const& text)
{
    m_note = text;
    refreshState();
}

QStringList ReactionsView::posed() const
{
    QStringList names;
    Scene const& before = m_recording->before;
    for (Layer const& now : m_document->scene().layers) {
        int const was = before.layerIndex(now.id);
        bool changed = was >= 0 && now.id != m_recording->lead.source && before.layers[was].keys != now.keys;
        for (ValueLink const& link : now.links) {
            FunctionColumn const *const a = m_document->scene().function(link.function), *const b = before.function(link.function);
            changed = changed || (was >= 0 && now.id != m_recording->lead.source && a && b && !a->sameValues(*b));
        }
        if (changed)
            names << now.name;
    }
    return names;
}

void ReactionsView::refresh()
{
    if (m_working)
        return;
    if (m_recording) {
        Scene const& scene = m_document->scene();
        if (scene.layerIndex(m_recording->lead.source) < 0) {
            m_recording.reset();
            m_note = tr("Recording stopped: the layer reacted to is gone.");
        } else if (scene.frameCount() != m_recording->before.frameCount()) {
            m_recording.reset();
            m_note = tr("Recording stopped: the scene has another length.");
        }
    }
    refreshList();
    refreshState();
}

void ReactionsView::refreshList()
{
    Scene const& scene = m_document->scene();
    QTreeWidgetItem const* const current = m_list->currentItem();
    QVariant const keep[] = {current ? current->data(0, LayerRole) : QVariant(), current ? current->data(0, ReactionRole) : QVariant(),
                             current ? current->data(0, StopRole) : QVariant()};
    QSignalBlocker const quiet(m_list);
    m_list->clear();
    // One heading for each value reacted to, then who reacts and how at each place.
    QMap<std::tuple<int, int, int>, QTreeWidgetItem*> headings;
    for (Layer const& layer : scene.layers)
        for (int r = 0; r < layer.reactions.size(); ++r) {
            Reaction const& reaction = layer.reactions[r];
            QTreeWidgetItem*& heading = headings[{reaction.source, reaction.value, reaction.bone}];
            if (!heading) {
                int const source = scene.layerIndex(reaction.source);
                heading = new QTreeWidgetItem(m_list, {tr("%1: %2").arg(source >= 0 ? scene.layers[source].name : tr("(a layer that is gone)"), leadName(reaction))});
                heading->setFirstColumnSpanned(true);
                heading->setExpanded(true);
            }
            auto add = [&](QTreeWidgetItem* under, QStringList const& texts, int stop) {
                auto* const item = new QTreeWidgetItem(under, texts);
                item->setData(0, LayerRole, layer.id);
                item->setData(0, ReactionRole, r);
                item->setData(0, StopRole, stop);
                item->setToolTip(1, texts.value(1));
                if (keep[0] == layer.id && keep[1] == r && keep[2] == stop)
                    m_list->setCurrentItem(item);
                return item;
            };
            QTreeWidgetItem* const who = add(heading, {layer.name, timingText(reaction)}, -1);
            who->setExpanded(true);
            for (int s = 0; s < reaction.stops.size(); ++s)
                add(who, {valueText(reaction, reaction.stops[s].at), changeText(reaction.stops[s].change)}, s);
        }
}

void ReactionsView::refreshValues(int layer)
{
    Scene const& scene = m_document->scene();
    int const bones = layer >= 0 ? std::max(0, int(scene.layers[layer].bonesAt(m_timeline->currentFrame()).size()) - 1) : 0;
    int const had = m_recording && m_recording->lead.bone >= 0 ? kFirstBone + m_recording->lead.bone : m_value->currentData().toInt();
    int const values = m_value->findData(kFirstBone) >= 0 ? m_value->findData(kFirstBone) : m_value->count();
    if (m_value->count() - values == bones)
        return;
    QSignalBlocker const quiet(m_value);
    while (m_value->count() > values + bones)
        m_value->removeItem(m_value->count() - 1);
    for (int b = m_value->count() - values; b < bones; ++b)
        m_value->addItem(tr("Bone %1").arg(b + 1), kFirstBone + b);
    m_value->setCurrentIndex(std::max(0, m_value->findData(had)));
}

void ReactionsView::refreshState()
{
    Scene const& scene = m_document->scene();
    int const layer = recording() ? scene.layerIndex(m_recording->lead.source) : m_timeline->currentLayer();
    bool const can = layer >= 0 && layer < scene.layers.size() && m_timeline->hasParameters(layer);
    m_source->setFullText(can ? tr("When %1 changes").arg(scene.layers[layer].name) : tr("No layer to react to"));
    refreshValues(can ? layer : -1);
    m_value->setEnabled(can && !recording());
    QString text = m_note;
    if (recording() && can) {
        Reaction const& lead = m_recording->lead;
        double const now = lead.read(scene.poseOf(layer, m_timeline->currentFrame()));
        QStringList const names = posed();
        QString const way = tr("%1 from %2 to %3.").arg(leadName(lead), valueText(lead, lead.rest), valueText(lead, now));
        QString const next = names.isEmpty() ? tr("Change it, then pose the layers that should react.") : tr("Reacting: %1.").arg(names.join(QStringLiteral(", ")));
        text = (text.isEmpty() ? QString() : text + QLatin1Char('\n')) + way + QLatin1Char(' ') + next;
    } else if (text.isEmpty()) {
        text = can ? tr("Record, change this layer, pose the others as they should follow, then keep it. Your keyframes go back to how they were.")
                   : tr("Pick a layer that can be posed.");
    }
    m_state->setText(text);
    m_record->setText(recording() ? tr("Keep Reaction") : tr("Record Reaction"));
    m_record->setToolTip(recording() ? tr("Put the keyframes back and make the poses a reaction") : tr("Start showing what should happen when this layer changes"));
    m_record->setEnabled(can);
    m_cancel->setVisible(recording());
    bool const removable = !recording() && picked();
    refreshTiming();
    m_remove->setEnabled(removable);
    m_actions->setChecked(QStringLiteral("RecordReaction"), recording());
    auto enable = [this](char const* id, bool on) {
        if (QAction* const action = m_actions->action(QLatin1String(id)))
            action->setEnabled(on);
    };
    enable("RecordReaction", can);
    enable("CancelReaction", recording());
    enable("RemoveReaction", removable);
}
