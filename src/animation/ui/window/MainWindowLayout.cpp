// Eclipse - the main window: the Camera view docked, floating or shown; the view in use; toolbars; the Windows menu; the Drawing window.
#include "animation/ui/window/MainWindow.h"
#include "animation/ui/window/CameraRenderFooter.h"
#include "animation/ui/window/WorkAreaPopup.h"

#include <QMouseEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QHash>
#include <QSet>
#include <QToolButton>
#include <QMenu>
#include <QToolBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QWidgetAction>
#include <QWindow>

#include <algorithm>

#include "actions/manager/ActionManager.h"
#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include "canvas/Canvas.h"
#include "canvas/TextEntry.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/io/MovieExport.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/CollapseHandle.h"
#include "animation/ui/window/DrawingInputNotice.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "animation/ui/window/WelcomeDialog.h"
#include "animation/ui/views/DepthView.h"
#include "animation/ui/views/LipSyncView.h"

#include "animation/ui/window/MainWindowPrivate.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include "model/geometry/Deform.h"
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include "animation/ui/panels/ColourEditor.h"
#include <QDateTime>
#include <QRegularExpression>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QListWidget>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QProgressDialog>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTime>
#include <QTreeWidget>
#include <QScreen>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyle>
#include <QVBoxLayout>
#include "actions/dialogs/ShortcutsDialog.h"
#include "animation/ui/views/NodeView.h"
#include "animation/ui/panels/PalettePanel.h"
#include "animation/ui/panels/SubstitutionPanel.h"
#include "animation/ui/timeline/FunctionView.h"
#include "animation/ui/panels/LibraryView.h"
#include "animation/ui/timeline/Xsheet.h"
#include "audio/lipsync/LipSync.h"
#include "animation/ui/views/PerspectiveView.h"

Qt::DockWidgetArea MainWindow::cameraDockArea() const
{
    return m_cameraDock ? dockWidgetArea(m_cameraDock) : Qt::NoDockWidgetArea;
}

void MainWindow::setCameraDocked(Qt::DockWidgetArea area, bool tabbed)
{
    if (!m_cameraPanel)
        return;
    ViewTitleBar* const bar = m_cameraPanel->findChild<ViewTitleBar*>(QStringLiteral("CameraTitleBar"));
    if (area == Qt::NoDockWidgetArea) {
        if (!m_cameraDock)
            return;
        // Back into the middle.
        QDockWidget* const dock = m_cameraDock;
        m_cameraDock = nullptr;
        centralWidget()->layout()->addWidget(m_cameraPanel);
        m_cameraPanel->show();
        removeDockWidget(dock);
        dock->deleteLater();
        setMiddleCollapsed(false);
        if (bar)
            bar->setDocked(0);
        return;
    }
    setCameraFloating(false);
    if (!m_cameraDock) {
        // A panel of its own; its strip of tabs and menu is the view's own, so the panel has no title bar of its own.
        m_cameraDock = new QDockWidget(tr("Camera"), this);
        m_cameraDock->setObjectName(QStringLiteral("CameraDock"));
        m_cameraDock->setTitleBarWidget(new QWidget(m_cameraDock));
        m_cameraDock->setFeatures(QDockWidget::DockWidgetMovable);
        m_cameraDock->setWidget(m_cameraPanel);
        m_cameraPanel->show();
    } else {
        removeDockWidget(m_cameraDock);
    }
    addDockWidget(area, m_cameraDock);
    if (tabbed) {
        // As a tab of the first panel shown on that side.
        for (QDockWidget* const d : std::as_const(m_docks))
            if (d != m_cameraDock && !d->isHidden() && !d->isFloating() && dockWidgetArea(d) == area) {
                tabifyDockWidget(d, m_cameraDock);
                break;
            }
    }
    m_cameraDock->show();
    m_cameraDock->raise();
    setMiddleCollapsed(true);
    if (bar)
        bar->setDocked(int(area));
}

void MainWindow::setCameraFloating(bool floating)
{
    if (floating == cameraFloating() || !m_cameraPanel)
        return;
    if (floating && m_cameraDock)
        setCameraDocked(Qt::NoDockWidgetArea);
    ViewTitleBar* const bar = m_cameraPanel->findChild<ViewTitleBar*>(QStringLiteral("CameraTitleBar"));
    if (floating) {
        QSize const size = m_cameraPanel->isVisible() ? m_cameraPanel->size() : QSize(900, 600);
        QPoint const at = centralWidget()->mapToGlobal(QPoint(30, 30));
        QWidget* const out = new QWidget(this, Qt::Window);
        out->setObjectName(QStringLiteral("CameraWindow"));
        out->setWindowTitle(tr("Camera"));
        // The Camera has its own shortcut window when floating. Keep the existing action and its native input rules.
        if (QAction* const play = m_actions->action(QStringLiteral("PlayToggle")))
            out->addAction(play);
        QVBoxLayout* const layout = new QVBoxLayout(out);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(m_cameraPanel);
        out->installEventFilter(this);
        out->resize(size);
        out->move(at);
        m_cameraWindow = out;
        auto updateRenderFooter = [this, out] {
            if (m_cameraWindow == out && !out->property("cameraRedockPending").toBool())
                camera_render_footer::update(m_cameraPanel, out, m_canvas->viewMode() == Canvas::ViewRender);
        };
        updateRenderFooter();
        m_cameraPanel->show();
        out->show();
        if (QWindow* const handle = out->windowHandle())
            connect(handle, &QWindow::screenChanged, out, updateRenderFooter);
        updateRenderFooter();
        setMiddleCollapsed(true);
    } else {
        QWidget* const out = m_cameraWindow;
        m_cameraWindow = nullptr;
        centralWidget()->layout()->addWidget(m_cameraPanel);
        camera_render_footer::update(m_cameraPanel, nullptr, m_canvas->viewMode() == Canvas::ViewRender);
        m_cameraPanel->show();
        out->removeEventFilter(this);
        out->hide();
        out->deleteLater();
        setMiddleCollapsed(false);
    }
    if (bar)
        bar->setFloating(floating);
}

void MainWindow::setCameraShown(bool shown)
{
    if (shown) {
        if (m_cameraWindow) {
            m_cameraWindow->raise();
            m_cameraWindow->activateWindow();
        } else if (m_cameraDock) {
            m_cameraDock->show();
            m_cameraDock->raise();
        } else {
            setMiddleCollapsed(false);
        }
        return;
    }
    setCameraFloating(false);
    setCameraDocked(Qt::NoDockWidgetArea);
    setMiddleCollapsed(true);
}

void MainWindow::setActiveView(QWidget* frame)
{
    if (frame == m_activeView)
        return;
    for (QWidget* w : {m_activeView, frame}) {
        if (!w)
            continue;
        w->setProperty("active", w == frame);
        w->update();
    }
    m_activeView = frame;
    m_actions->setActiveView(frame);
}

bool MainWindow::eventFilter(QObject* object, QEvent* event)
{
    // The first native maximize changes dock sizes before the widget's resize event.
    // Only carry the clean reference across that resize if nothing moved since restore.
    if (m_startupWorkspaceSizing != StartupWorkspaceSizing::None && object == windowHandle()) {
        if (event->type() == QEvent::Resize) {
            bool const pristine = m_startupWorkspaceSizing == StartupWorkspaceSizing::AwaitNativeResize
                && event->spontaneous() && isMaximized() && !isMinimized() && !windowHandle()->isExposed()
                && !m_workspacePreview && saveState(kLayoutVersion) == m_cleanWorkspace;
            m_startupWorkspaceSizing = pristine ? StartupWorkspaceSizing::KeepClean : StartupWorkspaceSizing::None;
        } else if (event->type() == QEvent::Expose || !isMaximized()) {
            m_startupWorkspaceSizing = StartupWorkspaceSizing::None;
        }
    }
    if (m_cameraPickPrompt && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress)) {
        // Select in Camera: the next click in the Camera view picks the layer; Escape (or a click elsewhere) lets go.
        if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            finishSelectInCamera(-1);
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            auto* const press = static_cast<QMouseEvent*>(event);
            if (object == m_canvas && press->button() == Qt::LeftButton) {
                int const picked = m_canvas->layerAt(press->position());
                if (picked < 0) {
                    statusBar()->showMessage(tr("Nothing there: click a layer's artwork in the Camera view (Escape to stop)."), 4000);
                    return true;
                }
                finishSelectInCamera(picked);
                return true;
            }
            QWidget* const pressed = qobject_cast<QWidget*>(object);
            if (pressed && pressed != m_cameraPickPrompt && !m_cameraPickPrompt->isAncestorOf(pressed) && pressed != m_canvas && !m_canvas->isAncestorOf(pressed))
                finishSelectInCamera(-1);
        }
    }
    // (When the user last did anything: saving by itself waits for a pause.)
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::KeyPress:
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::Wheel:
        m_lastInput.start();
        break;
    case QEvent::MouseMove:
        if (static_cast<QMouseEvent*>(event)->buttons() != Qt::NoButton)
            m_lastInput.start();
        break;
    default:
        break;
    }
    // A passive hover must not send keystrokes from a live drawing text entry to view shortcuts.
    if (m_focusOnEnter && event->type() == QEvent::Enter && !QApplication::activePopupWidget() && !QApplication::activeModalWidget()
        && !qobject_cast<TextEntry*>(QApplication::focusWidget()))
        if (QWidget* const over = qobject_cast<QWidget*>(object))
            for (QWidget* const view : {static_cast<QWidget*>(m_canvas), static_cast<QWidget*>(m_timeline), static_cast<QWidget*>(m_xsheet),
                                        static_cast<QWidget*>(m_nodeView)})
                if (view && view->isVisible() && (over == view || view->isAncestorOf(over)) && !view->hasFocus()
                    && !view->isAncestorOf(QApplication::focusWidget())) {
                    view->setFocus(Qt::MouseFocusReason);
                    break;
                }
    if ((event->type() == QEvent::Resize || event->type() == QEvent::Move) && !m_placePending
        && (object == centralWidget() || (qobject_cast<QDockWidget*>(object) && m_docks.contains(static_cast<QDockWidget*>(object))))) {
        m_placePending = true;
        QTimer::singleShot(0, this, [this] {
            m_placePending = false;
            placeCollapseArrows();
        });
    }
    // The window of the floating middle view closed: the view goes back into the middle.
    if (event->type() == QEvent::Close && object == m_cameraWindow && m_cameraWindow) {
        event->ignore();
        m_cameraWindow->setProperty("cameraRedockPending", true);
        QTimer::singleShot(0, this, [this] { setCameraFloating(false); });
        return true;
    }
    // A click anywhere in a view makes it the view in use.
    if (event->type() == QEvent::MouseButtonPress && object->isWidgetType()) {
        for (QWidget* w = static_cast<QWidget*>(object); w && w != this; w = w->parentWidget()) {
            if (w->objectName() == QLatin1String("ViewFrame") && (w->window() == this || w->window() == m_cameraWindow
                || m_docks.contains(qobject_cast<QDockWidget*>(w->window())))) {
                setActiveView(w);
                break;
            }
        }
    }
    return QMainWindow::eventFilter(object, event);
}

QDockWidget* MainWindow::dockOf(char const* objectName) const
{
    for (QDockWidget* d : m_docks)
        if (d->objectName() == QLatin1String(objectName))
            return d;
    return nullptr;
}


class WorkspaceShelf final : public QStackedWidget {
public:
    WorkspaceShelf(QToolBar* toolbar, QComboBox* workspace, QMenu* layout, QMenu* panels, QMenu* compact,
                   QAction* find, std::function<void()> restore)
        : QStackedWidget(toolbar), m_toolbar(toolbar), m_workspace(workspace)
    {
        setObjectName(QStringLiteral("WorkspaceShelf"));
        setFrameShape(QFrame::NoFrame);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        m_full = new QWidget(this);
        // The full page stays available to measure, but must not set the toolbar's minimum.
        m_full->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto* const row = new QHBoxLayout(m_full);
        row->setContentsMargins(5, 0, 4, 0);
        row->setSpacing(5);
        row->addStretch();      // (stands at the far end, away from what acts on the scene)
        auto* const caption = new QLabel(MainWindow::tr("Workspace"), m_full);
        caption->setObjectName(QStringLiteral("WorkspaceShelfCaption"));
        caption->setBuddy(workspace);
        row->addWidget(caption);
        row->addWidget(workspace);

        auto menuButton = [](QWidget* parent, char const* id, QString const& text, QMenu* menu) {
            auto* const button = new QToolButton(parent);
            button->setObjectName(QLatin1String(id));
            button->setText(text);
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setFocusPolicy(Qt::TabFocus);
            button->setMenu(menu);
            button->setPopupMode(QToolButton::InstantPopup);
            button->ensurePolished();
            return button;
        };

        m_layout = menuButton(m_full, "WorkspaceLayoutButton", MainWindow::tr("Layout"), layout);
        connect(m_layout, &QToolButton::clicked, this, [this, restore = std::move(restore)] {
            if (m_preview)
                restore();
        });
        row->addWidget(m_layout);

        m_panels = menuButton(m_full, "WorkspacePanelsButton", MainWindow::tr("Panels"), panels);
        m_panels->setToolTip(MainWindow::tr("Show or hide workspace panels"));
        row->addWidget(m_panels);

        auto findButton = [toolbar, find](QWidget* page, char const* id) {
            if (!find)
                return static_cast<QToolButton*>(nullptr);
            auto* const button = new QToolButton(page);
            button->setObjectName(QLatin1String(id));
            button->setDefaultAction(find);
            button->setIconSize(toolbar->iconSize());
            connect(toolbar, &QToolBar::iconSizeChanged, button, &QToolButton::setIconSize);
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            button->setFocusPolicy(Qt::StrongFocus);
            button->setAccessibleName(MainWindow::tr("Find Tools and Views"));
            return button;
        };
        m_find = findButton(m_full, "WorkspaceFindButton");
        if (m_find)
            row->addWidget(m_find);

        m_compactPage = new QWidget(this);
        m_compactPage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto* const small = new QHBoxLayout(m_compactPage);
        small->setContentsMargins(0, 0, 0, 0);
        small->setSpacing(5);
        m_compact = menuButton(m_compactPage, "WorkspaceCompactButton", MainWindow::tr("Workspace"), compact);
        int const compactWidth = m_compact->sizeHint().width();
        m_compactChrome = compactWidth - m_compact->fontMetrics().horizontalAdvance(m_compact->text());
        m_compact->setText(MainWindow::tr("Preset Preview"));
        m_compactMinimum = qMax(compactWidth, m_compact->sizeHint().width());
        small->addWidget(m_compact);
        m_compactFind = findButton(m_compactPage, "WorkspaceCompactFindButton");
        if (m_compactFind)
            small->addWidget(m_compactFind);
        small->addStretch();
        m_compactAction = new QWidgetAction(toolbar);
        m_compactAction->setDefaultWidget(this);
        // Associate the action with the same menu as the compact button.
        m_compactAction->setMenu(compact);

        addWidget(m_full);
        addWidget(m_compactPage);
        present(QString(), false);
        connect(toolbar, &QToolBar::orientationChanged, this, [this] {
            updateGeometry();
            choosePage();
        });
        choosePage();
        toolbar->addAction(m_compactAction);
    }

    void arrangeTabOrder()
    {
        // QWidgetAction reparents its shelf; set the order after the toolbar is installed.
        QWidget::setTabOrder(m_workspace, m_layout);
        QWidget::setTabOrder(m_layout, m_panels);
        if (m_find)
            QWidget::setTabOrder(m_panels, m_find);
        if (m_compactFind)
            QWidget::setTabOrder(m_compact, m_compactFind);
    }

    QSize sizeHint() const override
    {
        QSize const full = m_full->sizeHint();
        int const width = m_toolbar->orientation() == Qt::Horizontal ? full.width() : m_compactMinimum;
        return QSize(width, qMax(full.height(), m_compact->sizeHint().height()));
    }

    QSize minimumSizeHint() const override
    {
        return QSize(m_compactMinimum, sizeHint().height());
    }

    void present(QString const& name, bool preview)
    {
        m_preview = preview;
        m_name = name;
        QString const current = name.isEmpty() ? MainWindow::tr("Workspace") : MainWindow::tr("Workspace: %1").arg(name);
        m_workspace->setToolTip(current);
        m_layout->setText(preview ? MainWindow::tr("Preview: Restore") : MainWindow::tr("Layout"));
        m_layout->setPopupMode(preview ? QToolButton::MenuButtonPopup : QToolButton::InstantPopup);
        m_layout->setAccessibleName(preview ? MainWindow::tr("Restore My Layout") : MainWindow::tr("Workspace Layout"));
        m_layout->setToolTip(preview ? MainWindow::tr("Previewing preset defaults. Restore your workspace layout.")
                                     : MainWindow::tr("Preview, save or manage workspace layouts"));
        QString const accessible = preview ? MainWindow::tr("%1 (preset preview)").arg(current) : current;
        m_compact->setAccessibleName(accessible);
        m_compact->setToolTip(accessible);
        m_compactAction->setText(preview ? MainWindow::tr("Workspace: Preset Preview") : MainWindow::tr("Workspace"));
        updateCompact();
        for (auto* const button : {m_layout, m_compact}) {
            if (button->property("presetPreview").isValid() && button->property("presetPreview").toBool() == preview)
                continue;
            button->setProperty("presetPreview", preview);
            button->style()->unpolish(button);
            button->style()->polish(button);
            button->update();
        }
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QStackedWidget::resizeEvent(event);
        choosePage();
    }

private:
    void choosePage()
    {
        if (!m_compact)
            return;
        setCurrentWidget(m_toolbar->orientation() == Qt::Horizontal && width() >= m_full->sizeHint().width()
                             ? m_full : m_compactPage);
        updateCompact();
    }

    void updateCompact()
    {
        bool const horizontal = m_toolbar->orientation() == Qt::Horizontal;
        QFontMetrics const metrics = m_compact->fontMetrics();
        QString const current = m_name.isEmpty() ? MainWindow::tr("Workspace") : MainWindow::tr("Workspace: %1").arg(m_name);
        int const desired = qBound(m_compactMinimum, metrics.horizontalAdvance(current) + m_compactChrome, qMax(280, m_compactMinimum));
        int const findWidth = m_compactFind ? m_compactFind->sizeHint().width() + 5 : 0;
        bool const showFind = horizontal && m_compactFind && width() >= m_compactMinimum + findWidth;
        if (m_compactFind)
            m_compactFind->setVisible(showFind);
        int const buttonWidth = horizontal ? qBound(m_compactMinimum, width() - (showFind ? findWidth : 0), desired) : m_compactMinimum;
        m_compact->setFixedWidth(buttonWidth);
        if (m_preview)
            m_compact->setText(MainWindow::tr("Preset Preview"));
        else if (buttonWidth - m_compactChrome >= metrics.horizontalAdvance(current))
            m_compact->setText(QString(current).replace(u'&', QStringLiteral("&&")));
        else if (buttonWidth > m_compactMinimum + 20)
            m_compact->setText(metrics.elidedText(current, Qt::ElideRight, buttonWidth - m_compactChrome).replace(u'&', QStringLiteral("&&")));
        else
            m_compact->setText(MainWindow::tr("Workspace"));
    }

    QToolBar* const m_toolbar;
    QComboBox* const m_workspace;
    QWidget* m_full = nullptr;
    QWidget* m_compactPage = nullptr;
    QToolButton* m_layout = nullptr;
    QToolButton* m_panels = nullptr;
    QToolButton* m_find = nullptr;
    QToolButton* m_compact = nullptr;
    QToolButton* m_compactFind = nullptr;
    QWidgetAction* m_compactAction = nullptr;
    QString m_name;
    int m_compactMinimum = 0;
    int m_compactChrome = 0;
    bool m_preview = false;
};

void MainWindow::refreshWorkspaceShelf()
{
    if (m_workspaceShelf)
        m_workspaceShelf->present(m_workspace, bool(m_workspacePreview));
}

void MainWindow::createToolbars()
{
    auto add = [this](char const* id, Qt::ToolBarArea area) {
        QToolBar* const bar = m_actions->createToolbar(QLatin1String(id), this);
        if (bar) {
            addToolBar(area, bar);
            m_toolbars << bar;
        }
        return bar;
    };
    add("FileToolbar", Qt::TopToolBarArea);
    add("EditToolbar", Qt::TopToolBarArea);
    add("DrawingToolToolbar", Qt::LeftToolBarArea);
    // (A mode that changes what every drag does is always in sight: it is not among the toolbars that can be hidden.)
    if (QToolBar* const animate = m_actions->createToolbar(QStringLiteral("AnimateToolbar"), this)) {
        addToolBar(Qt::TopToolBarArea, animate);
        auto* const caption = new QLabel(tr("Animate"), animate);
        caption->setObjectName(QStringLiteral("AnimateCaption"));
        caption->setToolTip(tr("What moving a layer does to its keyframes"));
        animate->insertWidget(animate->actions().value(0), caption);
        animate->setToolButtonStyle(Qt::ToolButtonTextOnly);
    }
    if (QToolBar* const advanced = add("AdvancedAnimationToolbar", Qt::TopToolBarArea))
        advanced->hide();       // (shown from Windows > Toolbars)

    QToolBar* const workspace = new QToolBar(tr("Workspace"), this);
    workspace->setObjectName(QStringLiteral("WorkspaceToolbar"));
    m_workspaceBox = new QComboBox(workspace);
    m_workspaceBox->setObjectName(QStringLiteral("WorkspaceSelector"));
    m_workspaceBox->setAccessibleName(tr("Workspace"));
    m_workspaceBox->setFixedWidth(138);
    connect(m_workspaceBox, &QComboBox::currentTextChanged, this, [this](QString const& name) { switchWorkspace(name); });

    auto makeMenu = [workspace](char const* id, QString const& title) {
        auto* const menu = new QMenu(title, workspace);
        menu->setObjectName(QLatin1String(id));
        return menu;
    };
    QMenu* const layouts = makeMenu("WorkspaceLayoutMenu", tr("Layout"));
    connect(layouts, &QMenu::aboutToShow, this, [this, layouts] { onShowWorkspaces(layouts); });
    QMenu* const panels = makeMenu("WorkspacePanelsMenu", tr("&Panels"));
    connect(panels, &QMenu::aboutToShow, this, [this, panels] {
        panels->clear();
        auto canRestore = [this](Side side, Qt::DockWidgetArea area) {
            if (m_collapsing || m_collapsed[side].isEmpty())
                return false;
            auto const onEdge = [this, area](QDockWidget* dock) {
                return !dock->isFloating() && dockWidgetArea(dock) == area;
            };
            if (std::any_of(m_docks.cbegin(), m_docks.cend(),
                            [&](QDockWidget* dock) { return onEdge(dock) && !dock->isHidden(); }))
                return false;
            return std::any_of(m_collapsed[side].cbegin(), m_collapsed[side].cend(),
                               [&](QDockWidget* dock) { return m_docks.contains(dock) && onEdge(dock) && dock->isHidden(); });
        };
        struct Recovery {
            Side side;
            Qt::DockWidgetArea area;
            char const* id;
            QString text;
        };
        Recovery const recoveries[] = {
            {LeftSide, Qt::LeftDockWidgetArea, "WorkspaceRestoreLeftPanels", tr("Restore Left Panels")},
            {RightSide, Qt::RightDockWidgetArea, "WorkspaceRestoreRightPanels", tr("Restore Right Panels")},
            {TopSide, Qt::TopDockWidgetArea, "WorkspaceRestoreTopPanels", tr("Restore Top Panels")},
            {BottomSide, Qt::BottomDockWidgetArea, "WorkspaceRestoreBottomPanels", tr("Restore Bottom Panels")}
        };
        for (Recovery const& recovery : recoveries) {
            if (!canRestore(recovery.side, recovery.area))
                continue;
            auto* const action = panels->addAction(recovery.text);
            action->setObjectName(QLatin1String(recovery.id));
            connect(action, &QAction::triggered, this, [this, canRestore, side = recovery.side, area = recovery.area] {
                // The group might have been shown another way while the menu was open.
                if (canRestore(side, area))
                    toggleSide(side, true);
            });
        }
        if (!panels->actions().isEmpty())
            panels->addSeparator();
        onShowWindows(panels);
    });
    QAction* const find = m_actions->action(QStringLiteral("FindToolsAndViews"));
    if (find)
        find->setIconText(tr("Find"));
    QMenu* const compact = makeMenu("WorkspaceCompactMenu", tr("Workspace"));
    connect(compact, &QMenu::aboutToShow, this, [this, compact, panels, find] {
        onShowWorkspaces(compact);
        if (m_workspacePreview)
            for (QAction* const a : compact->actions())
                if (a->objectName() == QLatin1String("PreviewPresetDefaults")) {
                    compact->removeAction(a);
                    compact->insertAction(compact->actions().value(0), a);
                    break;
                }
        compact->insertSection(compact->actions().value(0), tr("Workspace: %1").arg(QString(m_workspace).replace(u'&', QStringLiteral("&&"))));
        compact->addSeparator();
        compact->addMenu(panels);
        if (find)
            compact->addAction(find);
    });
    m_workspaceShelf = new WorkspaceShelf(workspace, m_workspaceBox, layouts, panels, compact, find,
                                          [this] { toggleWorkspacePreview(); });
    addToolBar(Qt::TopToolBarArea, workspace);
    m_toolbars << workspace;
    createFlipToolbar();
    m_workspaceShelf->arrangeTabOrder();
}

void MainWindow::onShowToolbars(QMenu* menu)
{
    menu->clear();
    for (QToolBar* bar : std::as_const(m_toolbars)) {
        QAction* const a = menu->addAction(bar->windowTitle());
        a->setCheckable(true);
        a->setChecked(bar->isVisible());
        connect(a, &QAction::toggled, bar, &QToolBar::setVisible);
    }
}

void MainWindow::onShowCameras(QMenu* menu)
{
    // The cameras of the scene: the one it is seen through is ticked.
    menu->clear();
    Scene const& scene = m_document->scene();
    QVector<int> const cameras = scene.cameras();
    for (int l : cameras) {
        bool const available = scene.layers[l].cameraAvailable;
        QAction* const a = menu->addAction(available ? scene.layers[l].name : tr("%1 (not available)").arg(scene.layers[l].name));
        a->setCheckable(true);
        a->setEnabled(available);
        a->setChecked(l == scene.cameraIndex());
        int const id = scene.layers[l].id;
        connect(a, &QAction::triggered, this, [this, id] { m_document->setActiveCamera(m_document->scene().layerIndex(id)); });
    }
    if (cameras.isEmpty())
        menu->addAction(tr("No camera in the scene"))->setEnabled(false);
}

void MainWindow::onActionResetAllExceptZ()
{
    // As Reset All, but the layer stays as near or as far as it stands.
    Scene const& scene = m_document->scene();
    if (!m_timeline->hasParameters(layer()))
        return;
    Pose const now = scene.layers[layer()].poseAt(frame());
    Pose rest;
    rest.fx = now.fx;
    rest.z = now.z;
    if (now == rest)
        return;
    m_document->setKeyframe(layer(), frame(), rest, tr("Reset All Except Z"));
}

void MainWindow::onShowWindows(QMenu* menu)
{
    QString const cameraTitle = tr("Camera");
    QString const drawingTitle = tr("Drawing");
    QAction* const camera = menu->addAction(cameraTitle);
    camera->setCheckable(true);
    camera->setChecked(cameraShown());
    connect(camera, &QAction::toggled, this, &MainWindow::setCameraShown);
    QAction* const drawing = menu->addAction(drawingTitle);
    drawing->setCheckable(true);
    drawing->setChecked(drawingWindowView() && drawingWindowView()->window()->isVisible());
    connect(drawing, &QAction::toggled, this, &MainWindow::setDrawingWindowShown);
    QHash<QString, int> occurrences;
    ++occurrences[cameraTitle];
    ++occurrences[drawingTitle];
    for (QDockWidget const* dock : std::as_const(m_docks))
        ++occurrences[dock->windowTitle()];
    QSet<QString> labels{cameraTitle, drawingTitle};
    for (QDockWidget* dock : std::as_const(m_docks)) {
        QString const name = dock->windowTitle();
        QString label = name;
        if (occurrences.value(name) > 1) {
            QString const original = dock->property("defaultPanelTitle").toString();
            if (!original.isEmpty() && original != name)
                label = tr("%1 (%2)").arg(name, original);
            // User names can also match an already qualified label.
            QString const preferred = label;
            for (int n = 2; labels.contains(label) || (label != name && occurrences.contains(label)); ++n)
                label = tr("%1, panel %2").arg(preferred).arg(n);
        }
        labels.insert(label);
        label.replace(QLatin1Char('&'), QStringLiteral("&&"));
        QAction* const a = menu->addAction(label);
        a->setCheckable(true);
        a->setChecked(dock->isVisible());
        connect(a, &QAction::toggled, this, [this, dock](bool on) {
            if (!on)
                dock->hide();
            else if (restorePanelFold(dock))
                dock->raise();
            else
                showView(dock);
        });
    }

    // The native Windows menu can cut off panel names when Qt packs it into wide columns.
    QMenuBar const* const bar = menuBar();
    QAction* const heading = menu->menuAction();
    if (!bar->actions().contains(heading))
        return;
    static auto const popupName = QStringLiteral("AnimationWindowsScrollMenu");
    if (menu->objectName() == popupName) {
        menu->setStyleSheet(QString());
        menu->setObjectName(QString());
    }
    // An unopened menu can still report its previous screen; use the real invoking row.
    QWidget const* anchor = bar;
    QRect row = bar->actionGeometry(heading).intersected(bar->rect());
    if (auto const* parent = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        parent && parent != menu && parent->actions().contains(heading)) {
        anchor = parent;
        row = parent->actionGeometry(heading).intersected(parent->rect());
    }
    QScreen const* display = row.isEmpty() ? nullptr : QGuiApplication::screenAt(anchor->mapToGlobal(row.center()));
    if (!display)
        display = anchor->screen();
    if (display) {
        int const width = display->availableGeometry().width();
        if (menu->sizeHint().width() > width && menu->actionGeometry(camera).width() < width)
            work_area_popup::enableScrolling(*menu, popupName);
    }
}

void MainWindow::showView(QDockWidget* dock)
{
    if (!dock || dock->isVisible())
        return;
    // A view taken out of the arrangement has no place: it goes behind Tool Properties.
    if (!restoreDockWidget(dock)) {
        QDockWidget* const tool = dockOf("ToolPropertiesDock");
        if (tool && tool != dock && tool->isVisible() && !tool->isFloating())
            tabifyDockWidget(tool, dock);
        else
            addDockWidget(Qt::RightDockWidgetArea, dock);
    }
    dock->show();
    dock->raise();
}

void MainWindow::onActionToggleFullScreen(bool on)
{
    if (on == isFullScreen())
        return;
    // Qt drops WindowMaximized when entering full screen. Remember only the
    // native return mode for this session and let Qt restore the window.
    static constexpr auto returnMode = "maximizedBeforeFullScreen";
    if (on) {
        setProperty(returnMode, isMaximized());
        showFullScreen();
        return;
    }
    bool const wasMaximized = property(returnMode).toBool();
    setProperty(returnMode, QVariant());
    if (wasMaximized)
        showMaximized();
    else
        showNormal();
}

// Scene > Default Display: the whole scene, or the part under one group or peg, in the Camera view.
void MainWindow::onShowDisplays(QMenu* menu)
{
    menu->clear();
    Scene const& scene = m_document->scene();
    int const shown = scene.display != 0 ? scene.layerIndex(scene.display) : -1;
    QAction* const whole = menu->addAction(tr("Whole Scene"));
    whole->setCheckable(true);
    whole->setChecked(shown < 0);
    connect(whole, &QAction::triggered, this, [this] { m_document->setDisplay(-1); });
    menu->addSeparator();
    for (int l = int(scene.layers.size()) - 1; l >= 0; --l) {
        Layer const& layer = scene.layers[l];
        if (layer.kind != Layer::Group && layer.kind != Layer::Peg)
            continue;
        QAction* const a = menu->addAction(layer.name);
        a->setCheckable(true);
        a->setChecked(l == shown);
        int const id = layer.id;
        connect(a, &QAction::triggered, this, [this, id] { m_document->setDisplay(m_document->scene().layerIndex(id)); });
    }
}

Canvas* MainWindow::drawingWindowView() const
{
    QWidget* const window = findChild<QWidget*>(QStringLiteral("DrawingWindow"), Qt::FindDirectChildrenOnly);
    return window ? window->findChild<Canvas*>(QStringLiteral("DrawingWindowView")) : nullptr;
}

void MainWindow::setDrawingWindowShown(bool on)
{
    QWidget* window = findChild<QWidget*>(QStringLiteral("DrawingWindow"), Qt::FindDirectChildrenOnly);
    if (!on) {
        if (window)
            window->hide();
        return;
    }
    if (!window) {
        window = new QWidget(this, Qt::Window);
        window->setObjectName(QStringLiteral("DrawingWindow"));
        Canvas* const view = new Canvas(m_document, window);
        view->setObjectName(QStringLiteral("DrawingWindowView"));
        auto* const notice = new DrawingInputNotice(*view);
        view->setDrawingPressGuard([this, notice](Canvas::Tool tool) {
            if (!m_playTimer.isActive())
                return true;
            QString reason;
            if (tool == Canvas::Text)
                reason = tr("Pause playback before adding or editing text in Drawing.");
            else if (tool == Canvas::Eraser)
                reason = tr("Pause playback before erasing.");
            else if (tool == Canvas::Paint)
                reason = tr("Pause playback before painting.");
            else if (tool == Canvas::Select)
                reason = tr("Pause playback before moving artwork.");
            else
                reason = tr("Pause playback before drawing.");
            notice->showPlaybackReason(reason);
            return false;
        });
        if (QAction* const play = m_actions->action(QStringLiteral("PlayToggle")))
            connect(play, &QAction::toggled, notice, [notice](bool playing) {
                if (!playing)
                    notice->clearPlaybackReason();
            });
        view->setDrawingView(true);
        view->setLeader(m_canvas);
        applyLightTableAppearance(*view, settings());
        view->setCurrentCell(layer(), frame());
        // The active layer remains identifiable when its thumbnail label is clipped or hidden.
        auto const updateDrawingTitle = [view, window] {
            auto const& layers = view->document()->scene().layers;
            int const current = view->currentLayer();
            QString const name = current >= 0 && current < layers.size() ? layers[current].name : QString();
            QString const title = name.trimmed().isEmpty() ? tr("Drawing") : tr("Drawing: %1").arg(name);
            if (window->windowTitle() != title)
                window->setWindowTitle(title);
        };
        connect(view, &Canvas::currentCellChanged, window, updateDrawingTitle);
        connect(m_document, &Document::changed, window, updateDrawingTitle);
        updateDrawingTitle();
        if (QAction* const paste = m_actions->action(QStringLiteral("PasteInPlace")))
            window->addAction(paste);
        for (char const* id : {"EditCut", "EditCopy", "EditPaste"}) {
            QAction* const action = m_actions->action(QLatin1String(id));
            if (!action)
                continue;
            QShortcut* const shortcut = new QShortcut(action->shortcut(), window);
            connect(action, &QAction::changed, shortcut, [action, shortcut] { shortcut->setKey(action->shortcut()); });
            QString const command = QLatin1String(id);
            connect(shortcut, &QShortcut::activated, view, [view, command] {
                if (command == QLatin1String("EditCut")) view->cut();
                else if (command == QLatin1String("EditCopy")) view->copy();
                else view->paste();
            });
        }
        connect(m_timeline, &Timeline::currentCellChanged, view, &Canvas::setCurrentCell);
        connect(view, &Canvas::message, this, [this](QString const& text) { statusBar()->showMessage(text, 6000); });
        // A small bar of its own: reference visibility and the zoom of this view.
        QToolBar* const bar = new QToolBar(window);
        bar->setObjectName(QStringLiteral("DrawingWindowBar"));
        bar->setIconSize(QSize(18, 18));
        QAction* const back = bar->addAction(tr("Back to Camera"));
        back->setObjectName(QStringLiteral("DrawingWindowBackToCamera"));
        QString const backHelp = tr("Show the Camera view and hide this Drawing window. Reopen Drawing from the Windows menu.");
        back->setToolTip(backHelp);
        if (auto* const button = qobject_cast<QToolButton*>(bar->widgetForAction(back))) {
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setFocusPolicy(Qt::TabFocus);
            button->setAccessibleDescription(backHelp);
        }
        connect(back, &QAction::triggered, this, [this, view] {
            // A keyboard activation can arrive before the current stroke releases.
            if (view->planeInputActive())
                return;
            // Hide, rather than close or recreate, the independent drawing view.
            setDrawingWindowShown(false);
            setCameraShown(true);
            m_canvas->setDrawingView(false);
            QWidget* const cameraWindow = m_canvas->window();
            cameraWindow->raise();
            cameraWindow->activateWindow();
            m_canvas->setFocus(Qt::OtherFocusReason);
        });
        bar->addSeparator();
        auto put = [&](char const* id, QString const& text) {
            QAction* const a = bar->addAction(text);
            if (QAction* const known = m_actions->action(QLatin1String(id)))
                a->setIcon(known->icon());
            a->setObjectName(QLatin1String(id) + QStringLiteral("Here"));
            return a;
        };
        QAction* const light = put("LightTable", tr("Light Table"));
        light->setCheckable(true);
        if (auto* const button = qobject_cast<QToolButton*>(bar->widgetForAction(light))) {
            button->setObjectName(QStringLiteral("DrawingWindowLightTable"));
            button->setFocusPolicy(Qt::TabFocus);
        }
        connect(light, &QAction::toggled, view, &Canvas::onActionLightTable);

        QAction* const onion = put("OnionSkinToggle", tr("Onion Skin"));
        onion->setObjectName(QStringLiteral("OnionSkinHere"));
        onion->setCheckable(true);
        onion->setChecked(view->onionSkin());
        onion->setToolTip(tr("Show or hide neighboring drawings in this Drawing window."));
        if (auto* const button = qobject_cast<QToolButton*>(bar->widgetForAction(onion))) {
            button->setObjectName(QStringLiteral("DrawingWindowOnionSkin"));
            button->setFocusPolicy(Qt::TabFocus);
            button->setAccessibleDescription(onion->toolTip());
        }
        connect(onion, &QAction::triggered, view, &Canvas::setOnionSkin);
        connect(view, &Canvas::onionChanged, onion, [view, onion] { onion->setChecked(view->onionSkin()); });

        connect(put("ZoomIn", tr("Zoom In")), &QAction::triggered, view, &Canvas::onActionZoomIn);
        connect(put("ZoomOut", tr("Zoom Out")), &QAction::triggered, view, &Canvas::onActionZoomOut);
        connect(put("ResetZoom", tr("Reset Zoom")), &QAction::triggered, view, &Canvas::onActionResetZoom);
        QVBoxLayout* const layout = new QVBoxLayout(window);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        layout->addWidget(bar);
        QString const side = settings().value(QStringLiteral("prefs/drawingThumbnails"), QStringLiteral("left")).toString();
        if (side == QLatin1String("none")) {
            layout->addWidget(view, 1);
        } else {
            SubstitutionPanel* const thumbnails = createSubstitutionPanel(window);
            thumbnails->setObjectName(QStringLiteral("DrawingWindowThumbnails"));
            thumbnails->setCurrentCell(layer(), frame());
            connect(m_timeline, &Timeline::currentCellChanged, thumbnails, &SubstitutionPanel::setCurrentCell);
            bool const across = side == QLatin1String("top") || side == QLatin1String("bottom");
            if (across)
                thumbnails->setMaximumHeight(170);
            else
                thumbnails->setMaximumWidth(190);
            QBoxLayout* const row = new QBoxLayout(across ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            row->setSpacing(0);
            bool const first = side == QLatin1String("left") || side == QLatin1String("top");
            if (first)
                row->addWidget(thumbnails);
            row->addWidget(view, 1);
            if (!first)
                row->addWidget(thumbnails);
            layout->addLayout(row, 1);
        }
        window->resize(700, 520);
        window->move(mapToGlobal(QPoint(width() - 760, 80)));
    }
    window->show();
    window->raise();
}
