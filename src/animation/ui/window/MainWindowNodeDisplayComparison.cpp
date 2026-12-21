// Eclipse - compare two exact Node View Displays without switching the live output.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/views/CameraFrameComparison.h"
#include "animation/ui/views/NodeView.h"
#include "animation/ui/window/NodeDisplayComparisonPlan.h"
#include "canvas/Canvas.h"
#include "canvas/FrameRender.h"
#include "model/document/Commands.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

QLabel* plain(QWidget* parent, QString const& text)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

}

void MainWindow::onActionCompareNodeDisplays()
{
    namespace Comparison = node_display_comparison;
    if (QApplication::activeModalWidget())
        return;
    auto const block = [this] {
        if (m_playTimer.isActive() || m_shuttleTimer.isActive())
            return tr("Pause playback before comparing Displays.");
        if (editingTemplate() || m_document->insideSymbol())
            return tr("Return to the scene before comparing its Displays.");
        auto const ownEditor = [this](Canvas const* canvas) { return canvas && canvas->document() == m_document; };
        auto const* other = drawingWindowView();
        for (Canvas const* canvas : {static_cast<Canvas const*>(m_canvas), other}) {
            if (!ownEditor(canvas))
                continue;
            if (canvas->textEntryActive())
                return tr("Finish or cancel the active Camera or Drawing text before comparing Displays.");
            if (canvas->planeInputActive())
                return tr("Finish or cancel the drawing gesture before comparing Displays.");
        }
        return QString();
    };

    QWidget* const parent = m_nodeView->window();
    auto const explain = [&](QString const& message) {
        statusBar()->showMessage(message, 6000);
        QToolTip::showText(parent->mapToGlobal(QPoint(22, 35)), message, parent);
    };
    if (QString const why = block(); !why.isEmpty()) {
        explain(why);
        return;
    }
    auto const& graph = m_document->scene().graph;
    if (!m_nodeView->graphMode() || graph.nodes.isEmpty()) {
        explain(tr("Compare Displays uses an authored Node View graph. The current layer stack was not changed."));
        return;
    }
    if (graph.nodes.size() > Comparison::maxNodes || graph.cables.size() > Comparison::maxCables) {
        explain(tr("This graph exceeds the comparison's limit of 48 nodes and 128 cables."));
        return;
    }
    int const primary = graph.display();
    qsizetype const choices = std::count_if(graph.nodes.cbegin(), graph.nodes.cend(), [](GraphNode const& n) {
        return n.kind == GraphNode::Display && n.group == 0 && n.id > 0;
    });
    if (choices < 2) {
        explain(tr("This graph needs two top-level Displays to compare."));
        return;
    }

    WindowFrameComparison state;
    int const pausedFrame = frame();
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("NodeDisplayComparisonDialog"));
    dialog.setWindowTitle(tr("Compare Displays"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const instructions = plain(&dialog, tr("Choose two Displays to render the same paused frame. This does not change which Display Camera uses."));
    layout->addWidget(instructions);
    auto* const scope = plain(&dialog, tr("Frame %1 • On the left: A. On the right: B.").arg(pausedFrame + 1));
    scope->setObjectName(QStringLiteral("NodeDisplayComparisonFrame"));
    layout->addWidget(scope);

    auto const makePicker = [&](bool right) {
        auto* const row = new QHBoxLayout;
        auto* const name = plain(&dialog, right ? tr("B (right):") : tr("A (left):"));
        auto* const picker = new QComboBox(&dialog);
        picker->setObjectName(right ? QStringLiteral("NodeDisplayComparisonB") : QStringLiteral("NodeDisplayComparisonA"));
        picker->setAccessibleName(right ? tr("Choose Display B, on the right") : tr("Choose Display A, on the left"));
        picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        picker->setMinimumContentsLength(21);
        picker->view()->setTextElideMode(Qt::ElideRight);
        picker->addItem(tr("Choose a Display"), 0);
        QFontMetrics const metrics(picker->font());
        int const maxText = std::clamp(parent->screen()->availableGeometry().width() - 115, 90, 418);
        for (auto const& node : graph.nodes) {
            if (node.kind != GraphNode::Display || node.group || node.id <= 0)
                continue;
            QString const role = node.id == primary ? tr("Scene output") : tr("Other Display");
            QString const id = tr("%1 #%2").arg(role).arg(node.id);
            QString const literal = node.name.isEmpty() ? tr("Display")
                : node.name.size() > 256 ? node.name.first(255) + QChar(0x2026) : node.name;
            QString const shortened = metrics.elidedText(literal, Qt::ElideRight,
                std::max(0, maxText - metrics.horizontalAdvance(id + u' ')));
            picker->addItem(id + u' ' + shortened, node.id);
            QString const full = tr("%1: %2").arg(id, literal);
            int const index = picker->count() - 1;
            picker->setItemData(index, QStringLiteral("<span>%1</span>").arg(full.toHtmlEscaped()), Qt::ToolTipRole);
            picker->setItemData(index, full, Qt::AccessibleTextRole);
        }
        name->setBuddy(picker);
        row->addWidget(name);
        row->addWidget(picker, 1);
        layout->addLayout(row);
        return picker;
    };
    auto* const a = makePicker(false);
    auto* const b = makePicker(true);

    auto* const stack = new QStackedWidget(&dialog);
    auto* const empty = plain(stack, tr("A bounded, local 2D preview. Nothing is rendered until you choose Render Comparison."));
    empty->setAlignment(Qt::AlignCenter);
    empty->setMinimumSize(125, 105);
    stack->addWidget(empty);
    auto* const images = new camera_frame_comparison::Preview(state, stack);
    images->setObjectName(QStringLiteral("NodeDisplayComparisonImage"));
    images->setAccessibleName(tr("Aligned renders of Displays A and B"));
    images->setAccessibleDescription(tr("Use the wipe slider to compare the same frame from both Displays. The checkerboard shows transparency."));
    stack->addWidget(images);
    layout->addWidget(stack, 1);

    auto* const controls = new QHBoxLayout;
    auto* const label = plain(&dialog, tr("Wipe:"));
    auto* const wipe = new QSlider(Qt::Horizontal, &dialog);
    wipe->setObjectName(QStringLiteral("NodeDisplayComparisonWipe"));
    wipe->setAccessibleName(tr("Amount of Display A shown"));
    wipe->setAccessibleDescription(tr("At zero only B is visible. At one hundred only A is visible."));
    wipe->setRange(0, 100);
    wipe->setValue(state.wipe);
    label->setBuddy(wipe);
    auto* const percent = plain(&dialog, tr("50%"));
    percent->setMinimumWidth(percent->fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 3);
    controls->addWidget(label);
    controls->addWidget(wipe, 1);
    controls->addWidget(percent);
    layout->addLayout(controls);
    auto* const feedback = plain(&dialog, {});
    feedback->setObjectName(QStringLiteral("NodeDisplayComparisonStatus"));
    layout->addWidget(feedback);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const render = buttons->addButton(tr("Render Comparison"), QDialogButtonBox::ActionRole);
    render->setObjectName(QStringLiteral("NodeDisplayComparisonRender"));
    render->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool live = true;
    QObject callbacks;
    auto const update = [&](QString const& notice = {}) {
        bool const pair = state.hasPair();
        stack->setCurrentIndex(pair ? 1 : 0);
        wipe->setEnabled(pair);
        images->update();
        int const first = a->currentData().toInt(), second = b->currentData().toInt();
        bool const distinct = first > 0 && second > 0 && first != second;
        render->setEnabled(live && distinct);
        if (!notice.isEmpty()) {
            feedback->setText(notice);
        } else if (distinct) {
            feedback->setText(tr("Ready to render the two selected outputs."));
        } else {
            feedback->setText(tr("Choose two different top-level Displays."));
        }
        for (auto* picker : {a, b}) {
            int const at = picker->currentIndex();
            picker->setToolTip(picker->itemData(at, Qt::ToolTipRole).toString());
            picker->setAccessibleDescription(picker->itemData(at, Qt::AccessibleTextRole).toString());
        }
    };
    auto const changedPick = [&] {
        state.frames = {};
        update();
    };
    connect(a, &QComboBox::currentIndexChanged, &callbacks, changedPick);
    connect(b, &QComboBox::currentIndexChanged, &callbacks, changedPick);
    auto const stale = [&] {
        if (!live)
            return;
        live = false;
        state.frames = {};
        a->setEnabled(false);
        b->setEnabled(false);
        update(tr("The scene or frame changed. Close this comparison and reopen it for the current frame."));
    };
    auto const checkFrame = [&] { if (frame() != pausedFrame) stale(); };
    connect(m_document, &Document::changed, &callbacks, stale);
    connect(m_document, &Document::resetDone, &callbacks, stale);
    connect(m_document, &Document::levelChanged, &callbacks, stale);
    connect(m_document->undoStack(), &QUndoStack::indexChanged, &callbacks, stale);
    connect(m_timeline, &Timeline::currentCellChanged, &callbacks, checkFrame);
    connect(&m_playTimer, &QTimer::timeout, &callbacks, stale);
    connect(&m_shuttleTimer, &QTimer::timeout, &callbacks, stale);

    connect(wipe, &QSlider::valueChanged, &callbacks, [&](int value) {
        state.wipe = value;
        percent->setText(tr("%1%").arg(value));
        images->update();
    });
    connect(render, &QPushButton::clicked, &callbacks, [&] {
        checkFrame();
        if (!live)
            return;
        if (QString const why = block(); !why.isEmpty()) {
            state.frames = {};
            update(why);
            return;
        }
        auto const& scene = m_document->scene();
        auto plan = Comparison::prepare(scene, pausedFrame, a->currentData().toInt(), b->currentData().toInt());
        if (!plan.issue.isEmpty()) {
            state.frames = {};
            update(plan.issue);
            return;
        }
        QSize const fullSize(scene.width, scene.height);
        Scene copy = scene;
        std::array<WindowFrameComparison::Frame, 2> made;
        for (size_t i = 0; i < made.size(); ++i) {
            copy.graph = std::move(plan.outputs[i]);
            QImage result = FrameRender::frame(copy, pausedFrame, plan.size);
            if (result.isNull() || result.size() != plan.size || result.format() != QImage::Format_ARGB32_Premultiplied) {
                state.frames = {};
                update(tr("The two Displays could not both be rendered as 8-bit output. No comparison is shown."));
                return;
            }
            made[i] = {std::move(result), pausedFrame + 1};
        }
        state.frames = std::move(made);
        QString const sizes = fullSize == plan.size
            ? tr("Rendered at %1 × %2.").arg(plan.size.width()).arg(plan.size.height())
            : tr("Preview rendered at %1 × %2. Scene size is %3 × %4.")
                .arg(plan.size.width()).arg(plan.size.height()).arg(fullSize.width()).arg(fullSize.height());
        update(tr("%1 The checkerboard shows transparency. Camera's output did not change.").arg(sizes));
    });

    update();
    auto const work = parent->screen()->availableGeometry();
    dialog.resize(QSize(610, 454).boundedTo((work.size() - QSize(26, 34)).expandedTo(QSize(1, 1))));
    QPoint const centre = parent->frameGeometry().center();
    int const x = work.left() + 9, y = work.top() + 9;
    dialog.move(std::clamp(centre.x() - dialog.width() / 2, x, std::max(x, work.right() - dialog.width() - 9)),
                std::clamp(centre.y() - dialog.height() / 2, y, std::max(y, work.bottom() - dialog.height() - 9)));
    a->setFocus();
    dialog.exec();
}
