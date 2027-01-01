#include "board/ui/BoardDockTitle.h"
#include "actions/theme/Theme.h"

#include <QMainWindow>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QToolButton>

void BoardDockTitle::addCaptionControl(QWidget& control)
{
    auto* const row = static_cast<QHBoxLayout*>(layout());
    // Share the existing caption's allocation without moving its left edge
    // or the Options and Close controls at the right.
    control.ensurePolished();
    m_label->setMinimumWidth(qMax(0, m_label->minimumWidth() - control.sizeHint().width()));
    m_label->setStyleSheet(QStringLiteral("QLabel#BoardDockTitleLabel { padding: 2px 5px; }"));
    row->insertWidget(row->indexOf(m_label) + 1, &control, 0, Qt::AlignVCenter);
}

void BoardDockTitle::addLeadingControl(QWidget& control)
{
    auto* const row = static_cast<QHBoxLayout*>(layout());
    row->insertWidget(row->indexOf(m_label) + 1, &control);
}

namespace {
class BoardDockOptionsMenu final : public QMenu {
public:
    using QMenu::QMenu;
    bool confirmingWithKeyboard() const { return m_confirmingWithKeyboard; }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        auto const key = event->key();
        QScopedValueRollback const confirming(m_confirmingWithKeyboard,
            key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space);
        QMenu::keyPressEvent(event);
    }

private:
    bool m_confirmingWithKeyboard = false;
};
}

BoardDockTitle::BoardDockTitle(QDockWidget* dock, std::function<void(QMenu*)> fillMenu)
    : QWidget(dock), m_dock(dock), m_fill(std::move(fillMenu)), m_label(new QLabel(dock->windowTitle(), this)),
      m_menuButton(new QToolButton(this)), m_close(new QToolButton(this)), m_menu(new BoardDockOptionsMenu(this))
{
    setObjectName(QStringLiteral("BoardDockTitle"));
    m_label->setObjectName(QStringLiteral("BoardDockTitleLabel"));
    m_label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_menuButton->setObjectName(QStringLiteral("BoardDockMenu"));
    m_menuButton->setText(QString(QChar(0x2026)));
    m_menuButton->setAutoRaise(true);
    Theme::face(*m_menuButton, "misc/more", 14);
    m_menuButton->setPopupMode(QToolButton::InstantPopup);
    m_menuButton->setMenu(m_menu);
    m_close->setObjectName(QStringLiteral("BoardDockClose"));
    m_close->setText(QString(QChar(0x00d7)));
    m_close->setAutoRaise(true);
    Theme::face(*m_close, "misc/close", 14);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(2, 1, 2, 1);
    row->setSpacing(0);
    row->addWidget(m_label);
    row->addStretch();
    row->addWidget(m_menuButton);
    row->addWidget(m_close);
    connect(m_menu, &QMenu::aboutToShow, this, &BoardDockTitle::rebuildMenu);
    connect(m_close, &QToolButton::clicked, dock, &QDockWidget::close);
    auto updateTitle = [this](QString const& title) {
        m_label->setText(title);
        m_menuButton->setAccessibleName(tr("%1 options").arg(title));
        m_menuButton->setToolTip(tr("%1 options: view commands, floating, docking and closing").arg(title));
        m_close->setAccessibleName(tr("Close %1").arg(title));
        m_close->setToolTip(m_close->accessibleName());
    };
    connect(dock, &QDockWidget::windowTitleChanged, this, updateTitle);
    updateTitle(dock->windowTitle());
    // Behind a tab the name is on the tab already; a neighbour opened or closed can change that.
    connect(dock, &QDockWidget::visibilityChanged, this, &BoardDockTitle::nameOnce);
    connect(dock, &QDockWidget::topLevelChanged, this, &BoardDockTitle::nameOnce, Qt::QueuedConnection);
    if (dock->parentWidget())
        dock->parentWidget()->installEventFilter(this);
}

void BoardDockTitle::nameOnce()
{
    auto const* const window = qobject_cast<QMainWindow const*>(m_dock->parentWidget());
    bool tabbed = false;
    if (window && !m_dock->isFloating())
        for (QDockWidget const* other : window->tabifiedDockWidgets(m_dock))
            tabbed = tabbed || !other->isHidden();
    m_label->setVisible(!tabbed);
}

bool BoardDockTitle::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::LayoutRequest && watched == m_dock->parentWidget())
        nameOnce();
    return QWidget::eventFilter(watched, event);
}

BoardDockTitle::DockActions BoardDockTitle::addDockActions(QMenu& menu, QDockWidget const& dock)
{
    QAction* floating = menu.addAction(dock.isFloating() ? tr("Dock View") : tr("Float View"));
    floating->setObjectName(QStringLiteral("BoardDockFloat"));
    QAction* close = menu.addAction(tr("Close View"));
    close->setObjectName(QStringLiteral("BoardDockCloseView"));
    return {floating, close};
}

bool BoardDockTitle::confirmingWithKeyboard() const
{
    return static_cast<BoardDockOptionsMenu const*>(m_menu)->confirmingWithKeyboard();
}

void BoardDockTitle::rebuildMenu()
{
    m_menu->clear();
    if (m_fill) {
        m_fill(m_menu);
        if (!m_menu->isEmpty())
            m_menu->addSeparator();
    }
    bool const dockAction = m_dock->isFloating();
    auto const [floating, close] = addDockActions(*m_menu, *m_dock);
    connect(floating, &QAction::triggered, this, [this, dockAction] {
        bool const wasFloating = m_dock->isFloating();
        bool const keyboardDock = dockAction && wasFloating
            && confirmingWithKeyboard();
        m_dock->setFloating(!wasFloating);
        if (keyboardDock && !m_dock->isFloating())
            emit keyboardDocked();
    });
    connect(close, &QAction::triggered, m_dock, &QDockWidget::close);
}

void BoardDockTitle::contextMenuEvent(QContextMenuEvent* event)
{
    if (m_dock->isFloating() && event->reason() == QContextMenuEvent::Mouse && rect().contains(event->pos())) {
        auto* const part = childAt(event->pos());
        if (!part || part == m_label) {
            event->accept();
            if (!m_menu->isVisible())
                m_menu->popup(event->globalPos());
            return;
        }
    }
    QWidget::contextMenuEvent(event);
}

void BoardDockTitle::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_dock->features().testFlag(QDockWidget::DockWidgetFloatable)) {
        m_dock->setFloating(!m_dock->isFloating());
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
