// Eclipse - the Timeline's explicit review and apply path for a closed peg position cycle.
#include "animation/ui/window/MainWindow.h"

#include "actions/manager/ActionManager.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/window/ElidedLabel.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
class CycleButton final : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && hasFocus() && isEnabled()) {
            auto* const key = static_cast<QKeyEvent*>(event);
            // Space activates the focused button, even if the window's Play command was remapped to Space.
            if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
                key->accept();
                return true;
            }
        }
        return QToolButton::event(event);
    }
};

QLabel* words(QWidget& owner, QString const& text)
{
    auto* const label = new QLabel(text, &owner);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
} // namespace

int MainWindow::selectedRepeatPeg() const
{
    if (!m_timeline || !m_document)
        return 0;
    int const selected = m_timeline->currentLayer();
    auto const& layers = m_document->scene().layers;
    if (selected < 0 || selected >= layers.size() || m_timeline->rowOfLayer(selected) < 0
        || m_timeline->selectionFirstFrame() >= m_timeline->selectionLastFrame()
        || m_timeline->selectedLayers() != QVector<int>{selected})
        return 0;
    auto const& layer = layers.at(selected);
    return layer.kind == Layer::Peg ? layer.id : 0;
}

void MainWindow::addRepeatPegCycle(ViewTitleBar& bar)
{
    auto* const button = new CycleButton(&bar);
    auto const title = tr("Repeat Transform Cycle");
    button->setObjectName(QStringLiteral("RepeatTransformCycle"));
    button->setProperty("viewUtility", true);
    button->setText(tr("Cycle…"));
    button->setToolTip(title);
    button->setAccessibleName(title);
    button->setAccessibleDescription(tr("Review repeating Position X and Y from the selected closed cycle into frames with no keys on this peg."));
    button->setAutoRaise(true);
    button->setFixedHeight(20);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    // A pointer hit must not first focus out and accept an uncommitted numeric entry.
    button->setFocusPolicy(Qt::TabFocus);
    button->hide();
    bar.setDockUtility(button);
    auto const refresh = [this, button, &bar] {
        bool const show = selectedRepeatPeg() > 0;
        if (show == button->isHidden()) {
            button->setVisible(show);
            bar.refresh();
        }
    };
    connect(m_document, &Document::changed, button, refresh);
    connect(m_timeline, &Timeline::currentCellChanged, button, refresh);
    connect(m_timeline, &Timeline::selectionChanged, button, refresh);
    connect(button, &QToolButton::clicked, this, [this, button] { reviewRepeatPegCycle(*button); });
    refresh();
}

void MainWindow::reviewRepeatPegCycle(QToolButton& button)
{
    if (m_reviewingTransformCycle || QApplication::activeModalWidget())
        return;
    auto const report = [this, &button](QString const& text) {
        statusBar()->showMessage(text, 7000);
        if (button.isVisible() && button.window() != this)
            QToolTip::showText(button.mapToGlobal(QPoint(0, button.height())), text, &button);
    };
    auto const unavailable = [this]() -> QString {
        if (m_playTimer.isActive() || m_shuttleTimer.isActive() || m_mini || (m_shuttle && m_shuttle->isSliderDown()))
            return tr("Pause playback or stop shuttling before repeating a transform cycle.");
        if (m_dbReadOnly || !m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            return tr("Repeat Transform Cycle needs an editable standalone Animation scene.");
        if (m_timeline->hasPendingEntry() || (m_xsheet && m_xsheet->hasPendingEntry()))
            return tr("Finish or cancel the active Timeline or Xsheet entry before repeating a transform cycle.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing. Return finishes it; Escape cancels it.");
        if ((m_canvas && m_canvas->planeInputActive()) || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before repeating a transform cycle.");
        return {};
    };
    if (QString const reason = unavailable(); !reason.isEmpty()) {
        report(reason);
        return;
    }

    int const layerId = selectedRepeatPeg();
    int const first = m_timeline->selectionFirstFrame(), last = m_timeline->selectionLastFrame();
    Document* const document = m_document;
    QString const path = m_path;
    auto const current = [&] {
        return m_document == document && m_path == path && button.isVisible() && m_timeline->hasTransformKeySpan()
            && selectedRepeatPeg() == layerId && m_timeline->selectionFirstFrame() == first && m_timeline->selectionLastFrame() == last;
    };
    if (layerId <= 0 || !current()) {
        report(tr("Select a frame span on one peg row in the Timeline."));
        return;
    }
    QScopedValueRollback<bool> const reviewing(m_reviewingTransformCycle, true);

    QDialog dialog(button.window());
    dialog.setObjectName(QStringLiteral("RepeatTransformCycleDialog"));
    dialog.setWindowTitle(tr("Repeat Transform Cycle"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const intro = words(dialog, tr("Repeat only linear Position X and Y on one peg. Children follow the peg. "
                                         "Existing keys, other channels, drawing exposures and scene length stay as authored."));
    layout->addWidget(intro);

    auto* const source = new ElidedLabel(&dialog);
    source->setObjectName(QStringLiteral("RepeatTransformCycleSource"));
    source->setTextFormat(Qt::PlainText);
    source->setWidthMode(ElidedLabel::WidthMode::Readout);
    layout->addWidget(source);
    QLocale const numbers;
    auto const registerFrame = [&numbers](int f) { return numbers.toString(f + 1); };
    int const at = document->scene().layerIndex(layerId);
    if (at < 0)
        return;
    auto const identity = tr("Layer %1, ID %2: %3").arg(numbers.toString(at + 1), numbers.toString(layerId),
        document->scene().layers.at(at).name);
    source->setFullText(identity, QStringLiteral("<span>%1</span>").arg(identity.toHtmlEscaped()), {}, tr("Selected peg"));
    layout->addWidget(words(dialog, tr("Source frames %1 to %2.").arg(registerFrame(first), registerFrame(last))));

    auto* const control = new QHBoxLayout;
    auto* const count = new QSpinBox(&dialog);
    count->setObjectName(QStringLiteral("RepeatTransformCycleCount"));
    count->setAccessibleName(tr("Additional cycles"));
    count->setRange(1, Document::maxPegCycleRepeats);
    count->setValue(1);
    auto* const label = words(dialog, tr("Additional cycles:"));
    label->setBuddy(count);
    control->addWidget(label);
    control->addWidget(count);
    control->addStretch();
    layout->addLayout(control);

    auto* const table = new QTreeWidget(&dialog);
    table->setObjectName(QStringLiteral("RepeatTransformCycleKeys"));
    table->setAccessibleName(tr("Original and proposed position keys"));
    table->setHeaderLabels({tr("Source frame"), tr("New frame"), tr("Position X"), tr("Position Y")});
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->setMinimumSize(0, 75);
    table->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(table, 1);

    auto* const feedback = words(dialog, {});
    feedback->setObjectName(QStringLiteral("RepeatTransformCycleStatus"));
    layout->addWidget(feedback);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Position Keys"), QDialogButtonBox::AcceptRole);
    apply->setObjectName(QStringLiteral("RepeatTransformCycleApply"));
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    QString const staleMessage = tr("The scene, selection or active edit changed. Close this dialog and select the cycle again.");
    bool stale = false;
    Document::PegPositionCycle plan;
    auto const refresh = [&] {
        table->clear();
        QString reason;
        if (stale)
            reason = staleMessage;
        else if (!count->hasAcceptableInput())
            reason = tr("Enter a whole number of additional cycles.");
        else {
            plan = document->inspectPegPositionCycle(layerId, first, last, count->value());
            reason = plan.issue;
        }
        if (reason.isEmpty()) {
            auto append = [&](Document::PegPositionCycle::Key const& key, bool existing) {
                auto* const item = new QTreeWidgetItem(table, QStringList{
                    registerFrame(key.from), existing ? tr("Keep") : registerFrame(key.to),
                    numbers.toString(key.x, 'g', QLocale::FloatingPointShortest),
                    numbers.toString(key.y, 'g', QLocale::FloatingPointShortest)});
                for (int n = 0; n < item->columnCount(); ++n)
                    item->setTextAlignment(n, Qt::AlignRight | Qt::AlignVCenter);
            };
            for (auto const& key : plan.source)
                append(key, true);
            for (auto const& key : plan.generated)
                append(key, false);
        }
        feedback->setText(reason.isEmpty() ? tr("Add %1 keys. Repeated frame band: %2 to %3, sharing the unchanged key at frame %4.")
            .arg(numbers.toString(plan.generated.size()), registerFrame(plan.last + 1), registerFrame(plan.end), registerFrame(plan.last))
            : reason);
        apply->setEnabled(reason.isEmpty());
    };
    auto const invalidate = [&] {
        if (!stale) {
            stale = true;
            refresh();
        }
    };
    connect(count, &QSpinBox::textChanged, &dialog, refresh);
    connect(count, &QSpinBox::valueChanged, &dialog, refresh);
    connect(document, &Document::changed, &dialog, invalidate);
    connect(document, &Document::resetDone, &dialog, invalidate);
    connect(document, &Document::levelChanged, &dialog, invalidate);
    connect(document->undoStack(), &QUndoStack::indexChanged, &dialog, invalidate);
    connect(m_timeline, &Timeline::selectionChanged, &dialog, invalidate);
    connect(m_timeline, &Timeline::currentCellChanged, &dialog, invalidate);
    if (auto* const play = m_actions->action(QStringLiteral("PlayToggle")))
        connect(play, &QAction::toggled, &dialog, [&, play] {
            if (play->isChecked())
                invalidate();
        });
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        if (!stale && apply->isEnabled() && count->hasAcceptableInput() && count->value() == plan.repeats)
            dialog.accept();
    });
    refresh();
    dialog.resize(QSize(508, 372).boundedTo(button.screen()->availableGeometry().size() - QSize(24, 28)));
    count->setFocus(Qt::OtherFocusReason);
    count->selectAll();
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || !current()) {
        report(staleMessage);
        return;
    }
    if (QString const reason = unavailable(); !reason.isEmpty()) {
        report(reason);
        return;
    }
    // The reviewed list must also agree with a fresh model check before the keys-only Undo command can run.
    if (!document->repeatPegPositionCycle(plan)) {
        report(staleMessage);
        return;
    }
    report(tr("Position X/Y cycle repeated. Existing keys and scene length stayed in place."));
}
