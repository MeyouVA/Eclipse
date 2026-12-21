// Eclipse - a scene-session Camera comparison that never edits or seeks the scene.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/views/CameraFrameComparison.h"
#include "canvas/Canvas.h"
#include "canvas/FrameRender.h"
#include "model/document/Commands.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {
QLabel* plainLabel(QWidget* parent, char const* name = nullptr)
{
    auto* const label = new QLabel(parent);
    if (name)
        label->setObjectName(QLatin1String(name));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
} // namespace

void MainWindow::onActionCompareCameraFrames()
{
    if (QApplication::activeModalWidget())
        return;

    auto const blocked = [this] {
        if (m_playTimer.isActive())
            return tr("Pause playback before comparing Camera frames.");
        auto const editing = [this](Canvas const* canvas) {
            return canvas && canvas->document() == m_document && canvas->textEntryActive();
        };
        if (editing(m_canvas) || editing(drawingWindowView()))
            return tr("Finish or cancel the active Camera or Drawing text before comparing frames.");
        auto const usingPlane = [this](Canvas const* canvas) {
            return canvas && canvas->document() == m_document && canvas->planeInputActive();
        };
        if (usingPlane(m_canvas) || usingPlane(drawingWindowView()))
            return tr("Finish or cancel the drawing gesture before comparing frames.");
        if (m_document->currentSymbolId())
            return tr("Return to the scene before comparing its Camera frames.");
        return QString();
    };
    if (QString const reason = blocked(); !reason.isEmpty()) {
        statusBar()->showMessage(reason, 6000);
        return;
    }

    if (!m_frameComparison) {
        m_frameComparison = std::make_shared<WindowFrameComparison>();
        auto const clear = [state = m_frameComparison] { state->clear(); };
        connect(m_document, &Document::resetDone, this, clear);
        connect(m_document, &Document::levelChanged, this, clear);
    }
    auto const state = m_frameComparison;
    QWidget* const parent = m_canvas->window();
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("CameraFrameComparisonDialog"));
    dialog.setWindowTitle(tr("Compare Camera Frames"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const instructions = plainLabel(&dialog);
    instructions->setText(tr("Capture A, close this window to keep working, then capture B. You can capture the same frame twice, before and after an edit."));
    layout->addWidget(instructions);
    auto* const current = plainLabel(&dialog, "CameraFrameComparisonCurrent");
    layout->addWidget(current);

    auto* const images = new camera_frame_comparison::Preview(*state, &dialog);
    layout->addWidget(images, 1);

    auto* const captures = new QHBoxLayout;
    auto* const labels = new QHBoxLayout;
    auto* const a = plainLabel(&dialog, "CameraFrameComparisonA");
    auto* const b = plainLabel(&dialog, "CameraFrameComparisonB");
    labels->addWidget(a, 1);
    labels->addWidget(b, 1);
    layout->addLayout(labels);
    auto* const captureA = new QPushButton(tr("Capture A"), &dialog);
    captureA->setObjectName(QStringLiteral("CameraFrameComparisonCaptureA"));
    captureA->setAccessibleDescription(tr("Freeze the current rendered Camera frame in slot A."));
    auto* const captureB = new QPushButton(tr("Capture B"), &dialog);
    captureB->setObjectName(QStringLiteral("CameraFrameComparisonCaptureB"));
    captureB->setAccessibleDescription(tr("Freeze the current rendered Camera frame in slot B."));
    auto* const clear = new QPushButton(tr("Clear"), &dialog);
    clear->setObjectName(QStringLiteral("CameraFrameComparisonClear"));
    clear->setToolTip(tr("Discard both frozen frames without changing the scene."));
    captures->addWidget(captureA);
    captures->addWidget(captureB);
    captures->addWidget(clear);
    captures->addStretch(1);
    layout->addLayout(captures);

    auto* const controls = new QHBoxLayout;
    auto* const mode = new QComboBox(&dialog);
    mode->setObjectName(QStringLiteral("CameraFrameComparisonMode"));
    mode->setAccessibleName(tr("Comparison view"));
    mode->addItem(tr("Wipe"));
    mode->addItem(tr("Changed pixels"));
    mode->setCurrentIndex(state->changes && state->hasPair() ? 1 : 0);
    auto* const wipe = new QSlider(Qt::Horizontal, &dialog);
    wipe->setObjectName(QStringLiteral("CameraFrameComparisonWipe"));
    wipe->setAccessibleName(tr("Amount of frame A shown"));
    wipe->setAccessibleDescription(tr("Frame A is on the left. At zero only B is visible; at one hundred only A is visible."));
    wipe->setRange(0, 100);
    wipe->setValue(state->wipe);
    auto* const amount = plainLabel(&dialog, "CameraFrameComparisonWipePercent");
    amount->setMinimumWidth(amount->fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 3);
    controls->addWidget(mode);
    controls->addWidget(wipe, 1);
    controls->addWidget(amount);
    layout->addLayout(controls);

    auto* const result = plainLabel(&dialog, "CameraFrameComparisonResult");
    layout->addWidget(result);
    auto* const feedback = plainLabel(&dialog, "CameraFrameComparisonFeedback");
    layout->addWidget(feedback);
    auto* const box = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    for (auto* button : {captureA, captureB, clear, box->button(QDialogButtonBox::Close)})
        button->setAutoDefault(false);
    layout->addWidget(box);
    connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(m_document, &Document::resetDone, &dialog, &QDialog::reject);
    connect(m_document, &Document::levelChanged, &dialog, &QDialog::reject);

    QString notice;
    auto const dimensions = [](QSize size) { return tr("%1 × %2").arg(size.width()).arg(size.height()); };
    auto const description = [&](int slot) {
        QString const name = slot == 0 ? tr("A") : tr("B");
        auto const& captured = state->frames[size_t(slot)];
        return captured.image.isNull() ? tr("%1: Empty").arg(name)
            : tr("%1: Frame %2 (%3)").arg(name).arg(captured.number).arg(dimensions(captured.image.size()));
    };
    auto const refresh = [&] {
        Scene const& scene = m_document->scene();
        QSize const size(scene.width, scene.height);
        current->setText(tr("Current scene frame: %1. Output: %2.").arg(frame() + 1).arg(dimensions(size)));
        a->setText(description(0));
        b->setText(description(1));
        bool const pair = state->hasPair(), any = !state->size().isEmpty();
        if (pair && state->changes && !state->makeChangeMap()) {
            state->changes = false;
            QSignalBlocker const block(mode);
            mode->setCurrentIndex(0);
            notice = tr("There is not enough memory for the change map. The two captures are still available in Wipe.");
        }
        mode->setEnabled(pair);
        wipe->setEnabled(pair && !state->changes);
        amount->setText(tr("%1%").arg(state->wipe));
        clear->setEnabled(any);
        QString const changing = any && state->size() != size
            ? tr("The scene size changed. Clear the previous captures before capturing the new size.") : QString();
        captureA->setEnabled(changing.isEmpty());
        captureB->setEnabled(changing.isEmpty());
        if (pair && state->changes) {
            auto const count = state->changedCount;
            qint64 const total = qint64(state->size().width()) * state->size().height();
            result->setText(tr("%1 of %2 pixels changed (colour or opacity). Gold: changed. Dark: equal.").arg(count).arg(total));
        } else if (pair) {
            result->setText(tr("A is on the left; B is on the right. The checkerboard shows transparency."));
        } else {
            result->setText(tr("Capture both frames to enable Wipe and Changed pixels."));
        }
        feedback->setText(changing.isEmpty() ? notice : changing);
        images->update();
    };

    auto const capture = [&](int slot) {
        if (QString const reason = blocked(); !reason.isEmpty()) {
            notice = reason;
            refresh();
            return;
        }
        Scene const& scene = m_document->scene();
        QSize const size(scene.width, scene.height);
        if (!state->size().isEmpty() && state->size() != size) {
            refresh();
            return;
        }
        int const currentFrame = frame();
        if (QString const reason = camera_frame_comparison::captureProblem(scene, currentFrame); !reason.isEmpty()) {
            notice = reason;
            refresh();
            return;
        }
        QImage rendered = FrameRender::frame(scene, currentFrame, size);
        if (rendered.isNull() || rendered.size() != size || rendered.format() != QImage::Format_ARGB32_Premultiplied) {
            notice = tr("This frame could not be captured as an 8-bit Camera render. Previous captures were not changed.");
        } else {
            state->frames[size_t(slot)] = {std::move(rendered), currentFrame + 1};
            state->discardMap();
            notice = tr("Captured frame %1 in %2. No scene change was made.").arg(currentFrame + 1).arg(slot == 0 ? tr("A") : tr("B"));
        }
        refresh();
    };
    QObject callbacks;
    connect(captureA, &QPushButton::clicked, &callbacks, [&] { capture(0); });
    connect(captureB, &QPushButton::clicked, &callbacks, [&] { capture(1); });
    connect(clear, &QPushButton::clicked, &callbacks, [&] {
        state->clear();
        QSignalBlocker const stopMode(mode), stopWipe(wipe);
        mode->setCurrentIndex(0);
        wipe->setValue(state->wipe);
        notice = tr("Both captures cleared. The scene did not change.");
        refresh();
    });
    connect(mode, &QComboBox::currentIndexChanged, &callbacks, [&](int index) {
        state->changes = index == 1 && state->hasPair();
        refresh();
    });
    connect(wipe, &QSlider::valueChanged, &callbacks, [&](int value) {
        state->wipe = value;
        refresh();
    });
    connect(m_document, &Document::changed, &callbacks, refresh);
    connect(m_timeline, &Timeline::currentCellChanged, &callbacks, refresh);

    refresh();
    QRect const work = parent->screen()->availableGeometry();
    dialog.resize(QSize(608, 490).boundedTo((work.size() - QSize(22, 30)).expandedTo(QSize(1, 1))));
    QPoint const centre = parent->frameGeometry().center();
    int const minX = work.left() + 8, minY = work.top() + 8;
    dialog.move(std::clamp(centre.x() - dialog.width() / 2, minX, std::max(minX, work.right() - dialog.width() - 8)),
                std::clamp(centre.y() - dialog.height() / 2, minY, std::max(minY, work.bottom() - dialog.height() - 8)));
    if (captureA->isEnabled())
        captureA->setFocus();
    else
        box->button(QDialogButtonBox::Close)->setFocus();
    dialog.exec();
}
