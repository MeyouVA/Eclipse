// Eclipse - explicit session-only guide commands in the existing live Camera Options.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/views/CameraFrameComparison.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QActionGroup>
#include <QMenu>
#include <QStatusBar>
#include <QToolTip>

#include <memory>
#include <utility>

QString MainWindow::cameraRegistrationGuideBlock() const
{
    if (m_playTimer.isActive())
        return tr("Pause playback before changing the Registration Guide.");
    auto const editing = [this](Canvas const* view) {
        return view && view->document() == m_document && view->textEntryActive();
    };
    if (editing(m_canvas) || editing(drawingWindowView()))
        return tr("Finish or cancel the active Camera or Drawing text first.");
    auto const usingPlane = [this](Canvas const* view) {
        return view && view->document() == m_document && view->planeInputActive();
    };
    if (usingPlane(m_canvas) || usingPlane(drawingWindowView()))
        return tr("Finish or cancel the drawing gesture first.");
    if (m_document->currentSymbolId())
        return tr("Return to the scene before using its Registration Guide.");
    if (m_document->scene().colourManaged)
        return tr("The 8-bit Registration Guide does not support a colour-managed Camera.");
    if (!m_canvas->registrationGuideContext())
        return tr("Return to live Normal View to use the Registration Guide.");
    return {};
}

void MainWindow::addCameraRegistrationGuideMenu(QMenu& options)
{
    QMenu* const menu = options.addMenu(tr("Registration Guide"));
    menu->setObjectName(QStringLiteral("CameraRegistrationGuideMenu"));
    menu->menuAction()->setObjectName(menu->objectName());
    menu->setToolTipsVisible(true);

    auto const report = [this](QString const& text, bool refusal = false) {
        statusBar()->showMessage(text, 6000);
        if (refusal && m_cameraWindow)
            QToolTip::showText(m_canvas->mapToGlobal(QPoint(10, 8)), text, m_canvas);
    };
    auto const sceneSize = [this] {
        Scene const& scene = m_document->scene();
        return QSize(scene.width, scene.height);
    };
    auto const position = frame();
    QSize const size = sceneSize();
    QString const blocked = cameraRegistrationGuideBlock();
    bool const has = m_canvas->hasRegistrationGuide(), matches = has && m_canvas->registrationGuideSize() == size;
    int const guideFrame = m_canvas->registrationGuideFrame() + 1;
    QString const status = !blocked.isEmpty() ? blocked : !has ? tr("No frame captured") : !matches
        ? tr("Frame %1: hidden because the output size changed").arg(guideFrame)
        : tr("Frame %1, %2% (%3)").arg(guideFrame).arg(m_canvas->registrationGuideOpacity())
            .arg(m_canvas->registrationGuideShown() ? tr("shown") : tr("hidden"));
    menu->addAction(status)->setEnabled(false);

    // An open popup cannot silently capture a new frame or scene after the artist reviewed its label.
    auto const pending = std::make_shared<bool>(true);
    auto const invalidate = [menu, pending] {
        *pending = false;
        menu->close();
    };
    connect(m_document, &Document::resetDone, menu, invalidate);
    connect(m_document, &Document::levelChanged, menu, invalidate);
    connect(m_document, &Document::changed, menu, invalidate);
    // During playback this submenu is only a readout. Frame ticks must not hide its explanation.
    if (blocked.isEmpty())
        connect(m_timeline, &Timeline::currentCellChanged, menu, [this, position, invalidate] {
            if (frame() != position)
                invalidate();
        });
    auto const ready = [this, pending, report, position, sceneSize, size] {
        if (!*pending || frame() != position || sceneSize() != size) {
            report(tr("The scene or frame changed. Close Camera Options, then reopen Registration Guide."), true);
            return false;
        }
        if (QString const why = cameraRegistrationGuideBlock(); !why.isEmpty()) {
            report(why, true);
            return false;
        }
        return true;
    };

    QAction* const capture = menu->addAction(tr("Use Frame %1 as Registration Guide").arg(position + 1));
    capture->setObjectName(QStringLiteral("CameraRegistrationGuideCapture"));
    capture->setToolTip(tr("Freeze the rendered output as a see-through guide. It follows the output frame, not objects in the scene."));
    capture->setEnabled(blocked.isEmpty());
    connect(capture, &QAction::triggered, this, [this, ready, report, position] {
        if (!ready())
            return;
        QString why;
        QImage image = camera_frame_comparison::captureFrame(m_document->scene(), position, why);
        if (image.isNull() || !m_canvas->setRegistrationGuide(std::move(image), position)) {
            report(why.isEmpty() ? tr("The previous Registration Guide was kept. Capture again in live Camera.") : why, true);
            return;
        }
        report(tr("Frame %1 is the Registration Guide. It is not part of the scene or exports.").arg(position + 1));
    });

    QAction* const shown = menu->addAction(tr("Show Registration Guide"));
    shown->setObjectName(QStringLiteral("CameraRegistrationGuideShow"));
    shown->setCheckable(true);
    shown->setChecked(matches && m_canvas->registrationGuideShown());
    shown->setEnabled(blocked.isEmpty() && matches);
    connect(shown, &QAction::triggered, this, [this, ready](bool on) {
        if (ready())
            m_canvas->setRegistrationGuideShown(on);
    });

    QMenu* const opacity = menu->addMenu(tr("Opacity"));
    opacity->setObjectName(QStringLiteral("CameraRegistrationGuideOpacity"));
    opacity->menuAction()->setObjectName(opacity->objectName());
    opacity->setEnabled(blocked.isEmpty() && matches);
    auto* const choices = new QActionGroup(opacity);
    for (int value : {15, 35, 55, 75}) {
        QAction* const row = opacity->addAction(tr("%1%").arg(value));
        row->setObjectName(QStringLiteral("CameraRegistrationGuideOpacity%1").arg(value));
        row->setCheckable(true);
        row->setChecked(value == m_canvas->registrationGuideOpacity());
        choices->addAction(row);
        connect(row, &QAction::triggered, this, [this, ready, value] {
            if (ready())
                m_canvas->setRegistrationGuideOpacity(value);
        });
    }
    menu->addSeparator();
    QAction* const clear = menu->addAction(tr("Clear Registration Guide"));
    clear->setObjectName(QStringLiteral("CameraRegistrationGuideClear"));
    clear->setEnabled(blocked.isEmpty() && has);
    connect(clear, &QAction::triggered, this, [this, ready] {
        if (ready())
            m_canvas->clearRegistrationGuide();
    });
}
