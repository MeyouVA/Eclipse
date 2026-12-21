// Eclipse - exact, collision-checked preview for shifting a Timeline transform block.
#include "animation/ui/window/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "actions/manager/ActionManager.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/ElidedLabel.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

namespace {

QLabel* plainLabel(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QString literalHelp(QString const& value)
{
    return QStringLiteral("<span>%1</span>").arg(value.toHtmlEscaped());
}

} // namespace

void MainWindow::onActionShiftTransformKeys()
{
    auto const notice = [this](QString const& text) { statusBar()->showMessage(text, 6000); };
    auto const unavailable = [this]() -> QString {
        if (m_playTimer.isActive())
            return tr("Pause playback before shifting transform keys.");
        if (m_dbReadOnly)
            return tr("This scene is open to look at. Its transform keys were not changed.");
        if (!m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            return tr("Use Shift Transform Keys in a standalone Animation scene.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it.");
        if (m_canvas->planeInputActive() || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before shifting transform keys.");
        return {};
    };
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }

    auto const activeGrid = [this] {
        return m_timeline->isVisible() && !m_timeline->visibleRegion().isEmpty() && m_timeline->hasTransformKeySpan();
    };
    if (!activeGrid()) {
        notice(tr("Select a frame span across two or more main layer rows in the Timeline."));
        return;
    }
    Document* const document = m_document;
    QString const scenePath = m_path;
    QVector<int> const layers = m_timeline->selectedLayers();
    QVector<int> ids;
    for (int index : layers) {
        if (index < 0 || index >= document->scene().layers.size())
            return;
        ids.append(document->scene().layers[index].id);
    }
    int const first = m_timeline->selectionFirstFrame(), last = m_timeline->selectionLastFrame();
    auto const plan = document->inspectTransformKeyShift(ids, first, last);
    if (!plan.issue.isEmpty()) {
        notice(plan.issue);
        return;
    }

    QDialog dialog(m_timeline->window());
    dialog.setObjectName(QStringLiteral("ShiftTransformKeysDialog"));
    dialog.setWindowTitle(tr("Shift Transform Keys"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const instructions = plainLabel(tr("Move only the listed keys. Drawing exposures, camera keys and scene length stay on their original frames. "
                                              "Children can follow their parent, and in-betweens near unmoved keys can change."), &dialog);
    instructions->setWordWrap(true);
    layout->addWidget(instructions);
    QLocale const numbers;
    auto const range = [&](qint64 start, qint64 end) {
        return start == end ? numbers.toString(start + 1)
                            : tr("%1 to %2").arg(numbers.toString(start + 1), numbers.toString(end + 1));
    };
    auto* const scope = plainLabel(tr("Selected scene frames: %1").arg(range(first, last)), &dialog);
    scope->setObjectName(QStringLiteral("ShiftTransformKeysSource"));
    layout->addWidget(scope);

    auto* const controls = new QHBoxLayout;
    auto* const label = plainLabel(tr("Frame offset:"), &dialog);
    auto* const offset = new QSpinBox(&dialog);
    offset->setObjectName(QStringLiteral("ShiftTransformKeysOffset"));
    offset->setAccessibleName(tr("Frame offset"));
    offset->setAccessibleDescription(tr("A negative number moves the keys earlier. A positive number moves them later."));
    offset->setToolTip(offset->accessibleDescription());
    offset->setRange(1 - plan.sceneFrames, plan.sceneFrames - 1);
    offset->setValue(0);
    label->setBuddy(offset);
    controls->addWidget(label);
    controls->addWidget(offset);
    controls->addStretch();
    layout->addLayout(controls);

    auto* const review = new QTreeWidget(&dialog);
    review->setObjectName(QStringLiteral("ShiftTransformKeysReview"));
    review->setAccessibleName(tr("Transform keys and their proposed scene frames"));
    review->setRootIsDecorated(false);
    review->setUniformRowHeights(true);
    review->setMinimumSize(0, 65);
    review->setHeaderLabels({tr("Layer"), tr("Current frame"), tr("Proposed frame")});
    review->header()->setStretchLastSection(false);
    review->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    review->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    review->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    QVector<QPair<QTreeWidgetItem*, int>> entries;
    for (auto const& track : plan.tracks)
        for (int frame : track.keys) {
            auto* const item = new QTreeWidgetItem(review, QStringList{track.label, numbers.toString(frame + 1), QString()});
            item->setToolTip(0, literalHelp(track.label));
            entries.append({item, frame});
        }
    layout->addWidget(review, 1);

    auto* const feedback = new ElidedLabel(&dialog);
    feedback->setObjectName(QStringLiteral("ShiftTransformKeysStatus"));
    feedback->setTextFormat(Qt::PlainText);
    feedback->setWidthMode(ElidedLabel::WidthMode::Readout);
    layout->addWidget(feedback);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Shift Keys"), QDialogButtonBox::AcceptRole);
    apply->setObjectName(QStringLiteral("ShiftTransformKeysApply"));
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    QString const staleMessage = tr("The scene or selection changed. Close this dialog and select the keys again.");
    bool stale = false;
    auto const refresh = [&] {
        int const by = offset->value();
        bool const valid = !stale && offset->hasAcceptableInput();
        for (auto const& [item, frame] : entries) {
            qint64 const to = qint64(frame) + by;
            item->setText(2, !valid ? QString() : (to < 0 || to >= plan.sceneFrames ? tr("Out of scene") : numbers.toString(to + 1)));
        }
        QString const why = stale ? staleMessage : !valid ? tr("Enter a whole number of frames.")
                                                           : Document::transformKeyShiftConflict(plan, by);
        QString const text = why.isEmpty() ? tr("Proposed scene frames: %1. Ready to shift %2 keys.")
                            .arg(range(qint64(first) + by, qint64(last) + by), numbers.toString(entries.size())) : why;
        feedback->setFullText(text, literalHelp(text), {}, tr("Proposed scene frames"));
        apply->setEnabled(why.isEmpty());
    };
    auto const invalidate = [&] {
        stale = true;
        refresh();
    };
    connect(offset, &QSpinBox::valueChanged, &dialog, refresh);
    connect(offset, &QSpinBox::textChanged, &dialog, refresh);
    connect(document, &Document::changed, &dialog, invalidate);
    connect(m_timeline, &Timeline::selectionChanged, &dialog, invalidate);
    connect(m_timeline, &Timeline::currentCellChanged, &dialog, invalidate);
    if (QAction* const play = m_actions->action(QStringLiteral("PlayToggle")))
        connect(play, &QAction::toggled, &dialog, [&, play] {
            if (play->isChecked())
                invalidate();
        });
    refresh();
    QSize const room = dialog.parentWidget()->screen()->availableGeometry().size() - QSize(24, 32);
    dialog.resize(QSize(505, 384).boundedTo(room));
    offset->setFocus();
    offset->selectAll();
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (stale || document != m_document || scenePath != m_path || !activeGrid()
        || layers != m_timeline->selectedLayers() || first != m_timeline->selectionFirstFrame() || last != m_timeline->selectionLastFrame()) {
        notice(staleMessage);
        return;
    }
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }
    if (offset->hasAcceptableInput() && document->shiftTransformKeys(ids, first, last, offset->value()))
        notice(tr("Transform keys shifted. Drawing exposures and camera keys stayed in place."));
}
