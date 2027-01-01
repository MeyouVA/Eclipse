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
#include <QTreeWidget>
#include <QUndoStack>
#include <QVBoxLayout>

#include <cmath>

namespace {

enum { LayerRole = Qt::UserRole, ReactionRole, StopRole };

QString number(double v)
{
    return QLocale().toString(std::abs(v) < 0.005 ? 0.0 : v, 'f', std::abs(v - std::round(v)) < 0.005 ? 0 : 2);
}

QString valueText(int value, double v)
{
    if (value == Driver::Opacity)
        return QStringLiteral("%1%").arg(number(v * 100.0));
    return value == Driver::Angle || value == Driver::Skew ? number(v) + QChar(0x00b0) : number(v);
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
    m_cancel->setToolTip(tr("Put every layer back and keep nothing"));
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

    auto* const when = new QHBoxLayout;
    when->addWidget(m_source, 1);
    when->addWidget(m_value);
    auto* const buttons = new QHBoxLayout;
    buttons->addWidget(m_record, 1);
    buttons->addWidget(m_cancel);
    auto* const below = new QHBoxLayout;
    below->addStretch(1);
    below->addWidget(m_remove);
    auto* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addLayout(when);
    layout->addWidget(m_state);
    layout->addLayout(buttons);
    layout->addWidget(m_list, 1);
    layout->addLayout(below);

    actions->registerResponder(QStringLiteral("reactionsView"), this);
    connect(m_record, &QPushButton::clicked, this, [this] { onActionRecordReaction(!recording()); });
    connect(m_cancel, &QPushButton::clicked, this, &ReactionsView::onActionCancelReaction);
    connect(m_remove, &QPushButton::clicked, this, &ReactionsView::onActionRemoveReaction);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &ReactionsView::refreshState);
    connect(m_list, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        int const layer = m_document->scene().layerIndex(item->data(0, LayerRole).toInt());
        if (layer >= 0)
            m_timeline->setCurrentCell(layer, m_timeline->currentFrame());
    });
    connect(m_value, &QComboBox::currentIndexChanged, this, [this] {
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
        int const value = m_value->currentData().toInt();
        m_recording = Recording{scene, scene.layers[layer].id, value, Driver::read(scene.poseOf(layer, frame), value), m_document->undoStack()->index()};
        emit wanted();
        refreshState();
        return;
    }
    QString refused;
    {
        QScopedValueRollback<bool> const own(m_working, true);
        refused = m_document->recordReaction(m_recording->before, m_recording->source, m_recording->value, m_recording->rest, m_timeline->currentFrame());
    }
    // (Refused: the recording goes on, for what is missing to be done.)
    if (refused.isEmpty())
        m_recording.reset();
    else
        m_note = refused;
    refresh();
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
    QTreeWidgetItem const* const item = m_list->currentItem();
    if (recording() || !item || !item->isSelected() || !item->data(0, LayerRole).isValid())
        return;
    m_document->removeReaction(m_document->scene().layerIndex(item->data(0, LayerRole).toInt()), item->data(0, ReactionRole).toInt(), item->data(0, StopRole).toInt());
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
        bool changed = was >= 0 && now.id != m_recording->source && before.layers[was].keys != now.keys;
        for (ValueLink const& link : now.links) {
            FunctionColumn const *const a = m_document->scene().function(link.function), *const b = before.function(link.function);
            changed = changed || (was >= 0 && now.id != m_recording->source && a && b && !a->sameValues(*b));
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
        if (scene.layerIndex(m_recording->source) < 0) {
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
    QHash<QPair<int, int>, QTreeWidgetItem*> headings;
    for (Layer const& layer : scene.layers)
        for (int r = 0; r < layer.reactions.size(); ++r) {
            Reaction const& reaction = layer.reactions[r];
            QTreeWidgetItem*& heading = headings[{reaction.source, reaction.value}];
            if (!heading) {
                int const source = scene.layerIndex(reaction.source);
                heading = new QTreeWidgetItem(m_list, {tr("%1: %2").arg(source >= 0 ? scene.layers[source].name : tr("(a layer that is gone)"), LayerPanel::valueName(reaction.value))});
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
            QTreeWidgetItem* const who = add(heading, {layer.name}, -1);
            who->setExpanded(true);
            for (int s = 0; s < reaction.stops.size(); ++s)
                add(who, {valueText(reaction.value, reaction.stops[s].at), changeText(reaction.stops[s].change)}, s);
        }
}

void ReactionsView::refreshState()
{
    Scene const& scene = m_document->scene();
    int const layer = recording() ? scene.layerIndex(m_recording->source) : m_timeline->currentLayer();
    bool const can = layer >= 0 && layer < scene.layers.size() && m_timeline->hasParameters(layer);
    m_source->setFullText(can ? tr("When %1 changes").arg(scene.layers[layer].name) : tr("No layer to react to"));
    m_value->setEnabled(can && !recording());
    QString text = m_note;
    if (recording() && can) {
        double const now = Driver::read(scene.poseOf(layer, m_timeline->currentFrame()), m_recording->value);
        QStringList const names = posed();
        QString const way = tr("%1 from %2 to %3.").arg(LayerPanel::valueName(m_recording->value), valueText(m_recording->value, m_recording->rest), valueText(m_recording->value, now));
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
    QTreeWidgetItem const* const item = m_list->currentItem();
    bool const removable = !recording() && item && item->isSelected() && item->data(0, LayerRole).isValid();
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
