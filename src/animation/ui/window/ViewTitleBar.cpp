#include "animation/ui/window/ViewTitleBar.h"
#include "animation/ui/window/TimelinePopup.h"

#include <algorithm>

#include <QApplication>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QSettings>

#include <tuple>
#include <QToolButton>

namespace {
QString const timelineCommandOwner = QStringLiteral("TimelineOptionsCommandOwner");

bool isTimelineDock(QDockWidget const* dock)
{
    return dock && dock->objectName() == QLatin1String("TimelineDock");
}

// Selection follows the active view, not repeated presses on its button.
class ViewTabButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
protected:
    void nextCheckState() override {}
};
}

ViewTitleBar::ViewTitleBar(QMainWindow* window, QDockWidget* dock, QList<QDockWidget*> const* all)
    : QWidget(dock), m_window(window), m_dock(dock), m_all(all)
{
    build();
    refresh();
}

ViewTitleBar::ViewTitleBar(QString const& title, QWidget* parent) : QWidget(parent), m_titles({title})
{
    build();
    refresh();
}

QSize ViewTitleBar::sizeHint() const
{
    return QSize(120, 26);
}

QSize ViewTitleBar::minimumSizeHint() const
{
    return QSize(60, 26);
}

void ViewTitleBar::build()
{
    setObjectName(QStringLiteral("ViewTitleBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto button = [this](char const* name, QString const& text, QString const& tip) {
        QToolButton* const b = new QToolButton(this);
        b->setObjectName(QLatin1String(name));
        b->setProperty("viewUtility", true);
        b->setText(text);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::TabFocus);  // clicking a header need not take focus from the drawing
        b->setFixedSize(20, 20);
        return b;
    };
    m_menu = button("ViewMenuButton", QString(QChar(0x2026)), tr("View options"));
    QHBoxLayout* const layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 3, 4, 0);
    layout->setSpacing(2);
    layout->addWidget(m_menu);
    layout->addStretch(1);
    m_tabs = new QHBoxLayout;
    m_tabs->setContentsMargins(0, 0, 0, 0);
    m_tabs->setSpacing(1);
    layout->addLayout(m_tabs);
    connect(m_menu, &QToolButton::clicked, this, [this] { showViewMenu(); });
    m_close = button("ViewCloseButton", QString(QChar(0x00d7)), tr("Close View"));
    if (m_dock) {
        m_add = button("ViewAddButton", QStringLiteral("+"), tr("Add View"));
        layout->addWidget(m_add);
        connect(m_add, &QToolButton::clicked, this, [this] { showAddMenu(); });
        connect(m_close, &QToolButton::clicked, m_dock, &QDockWidget::close);
    } else {
        connect(m_close, &QToolButton::clicked, this, &ViewTitleBar::closeRequested);
    }
    layout->addWidget(m_close);
}

void ViewTitleBar::setContextWidget(QWidget* widget)
{
    auto* row = static_cast<QHBoxLayout*>(layout());
    int const index = row->indexOf(m_menu) + 1;
    auto* const space = row->itemAt(index);
    if (!space || !space->spacerItem())
        return;
    delete row->takeAt(index);
    auto* region = new QWidget(this);
    auto* contents = new QHBoxLayout(region);
    contents->setContentsMargins(5, 0, 4, 0);
    contents->addWidget(widget);
    // The region still fills the gap when its context is hidden, so the tabs don't move.
    row->insertWidget(index, region, 1);
}

QToolButton* ViewTitleBar::makeTab()
{
    auto* const b = new ViewTabButton(this);
    b->setObjectName(QStringLiteral("ViewTab"));
    b->setCheckable(true);
    b->setFixedHeight(23);
    b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    b->installEventFilter(this);
    connect(b, &QToolButton::clicked, this, [this, b] {
        chooseTab(m_tabs->indexOf(b), m_tabs->indexOf(QApplication::focusWidget()) >= 0);
    });
    return b;
}

void ViewTitleBar::refresh()
{
    // Reuse buttons by dock identity or central page index; renamed or duplicate labels must not displace keyboard focus.
    QList<QToolButton*> old;
    for (int i = 0; i < m_tabs->count(); ++i)
        old << qobject_cast<QToolButton*>(m_tabs->itemAt(i)->widget());
    bool const hadTabFocus = m_tabs->indexOf(QApplication::focusWidget()) >= 0;
    QToolButton* newTabStop = nullptr;
    QList<QDockWidget*> const previous = m_tabDocks;
    m_tabDocks.clear();
    int index = 0;
    auto tab = [&](QString const& title, bool active, QDockWidget* dock) {
        int const prior = dock ? previous.indexOf(dock) : index;
        auto* b = old.value(prior, nullptr);
        if (b)
            old[prior] = nullptr;
        else
            b = makeTab();
        if (dock)
            m_tabDocks << dock;
        if (m_tabs->indexOf(b) != index) {
            m_tabs->removeWidget(b);
            m_tabs->insertWidget(index, b);
        }
        b->setText(title);
        b->setProperty("current", active);
        if (active && !b->isChecked())
            newTabStop = b;
        b->setChecked(active);
        b->setFocusPolicy(active ? Qt::TabFocus : Qt::NoFocus);
        b->setAccessibleName(title);
        b->setAccessibleDescription(tr("Use the Left and Right arrow keys to switch views."));
        b->setToolTip(tr("%1: use Left or Right to switch views").arg(title));
        b->show();
        ++index;
    };
    if (m_dock) {
        auto const together = m_dock->isFloating() ? QList<QDockWidget*>() : m_window->tabifiedDockWidgets(m_dock);
        for (auto* d : *m_all)
            if (d == m_dock || (together.contains(d) && !d->isHidden()))
                tab(d->windowTitle(), d == m_dock, d);
    } else {
        for (int i = 0; i < m_titles.size(); ++i)
            tab(m_titles[i], i == m_current, nullptr);
    }
    for (auto* b : std::as_const(old)) {
        if (!b)
            continue;
        m_tabs->removeWidget(b);
        b->hide();
        b->setObjectName(QString());
        b->deleteLater();
    }
    if (newTabStop) {
        QWidget::setTabOrder(m_menu, newTabStop);
        QWidget::setTabOrder(newTabStop, m_add ? m_add : m_close);
        if (m_add)
            QWidget::setTabOrder(m_add, m_close);
        if (hadTabFocus)
            newTabStop->setFocus(Qt::TabFocusReason);
    }
    QString const title = m_dock ? m_dock->windowTitle() : m_titles.value(m_current);
    m_menu->setAccessibleName(tr("%1 options").arg(title));
    m_menu->setToolTip(tr("%1 options: view commands, floating, docking and closing").arg(title));
    m_close->setAccessibleName(tr("Close %1").arg(title));
    m_close->setToolTip(m_close->accessibleName());
    if (m_add) {
        m_add->setAccessibleName(tr("Add a view to %1").arg(title));
        m_add->setToolTip(m_add->accessibleName());
    }
}

void ViewTitleBar::focusCurrentTab()
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* b = qobject_cast<QToolButton*>(m_tabs->itemAt(i)->widget());
        if (b && b->isChecked()) {
            b->setFocus(Qt::TabFocusReason);
            return;
        }
    }
}

void ViewTitleBar::chooseTab(int index, bool focus)
{
    if (index < 0 || index >= m_tabs->count())
        return;
    if (!m_dock) {
        if (index != m_current)
            emit titleChosen(index);
        if (focus)
            focusCurrentTab();
    } else if (auto* d = m_tabDocks.value(index)) {
        if (d != m_dock) {
            d->show();
            d->raise();
        }
        if (auto* bar = qobject_cast<ViewTitleBar*>(d->titleBarWidget()); focus && bar)
            bar->focusCurrentTab();
    }
}

bool ViewTitleBar::eventFilter(QObject* watched, QEvent* event)
{
    if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) && m_tabs->count() > 1) {
        auto* key = static_cast<QKeyEvent*>(event);
        int const i = m_tabs->indexOf(qobject_cast<QWidget*>(watched));
        if (i >= 0 && key->modifiers() == Qt::NoModifier) {
            int next = i;
            switch (key->key()) {
            case Qt::Key_Left: case Qt::Key_Right: {
                bool const forward = (key->key() == Qt::Key_Right) != isRightToLeft();
                next = (i + (forward ? 1 : m_tabs->count() - 1)) % m_tabs->count();
                break;
            }
            case Qt::Key_Home: next = 0; break;
            case Qt::Key_End: next = m_tabs->count() - 1; break;
            default: return QWidget::eventFilter(watched, event);
            }
            // Navigation belongs to the strip only while a tab is focused, before window-wide playback shortcuts.
            event->accept();
            if (event->type() == QEvent::KeyPress)
                chooseTab(next, true);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ViewTitleBar::setTitles(QStringList const& titles, int current)
{
    m_titles = titles;
    m_current = std::clamp(current, 0, std::max(0, int(titles.size()) - 1));
    refresh();
}

QStringList ViewTitleBar::tabs() const
{
    QStringList names;
    for (int i = 0; i < m_tabs->count(); ++i)
        if (QToolButton* const b = qobject_cast<QToolButton*>(m_tabs->itemAt(i)->widget()))
            names << b->text();
    return names;
}

void ViewTitleBar::showAddMenu()
{
    // Every view that is not in this panel already; choosing one brings it here.
    QMenu menu(this);
    QList<QDockWidget*> const together = m_window->tabifiedDockWidgets(m_dock);
    for (QDockWidget* d : *m_all) {
        if (d == m_dock || (together.contains(d) && !d->isHidden()))
            continue;
        connect(menu.addAction(d->windowTitle()), &QAction::triggered, this, [this, d] {
            d->setFloating(false);
            m_window->tabifyDockWidget(m_dock, d);
            d->show();
            d->raise();
        });
    }
    if (menu.isEmpty())
        menu.addAction(tr("Every view is here"))->setEnabled(false);
    menu.exec(m_add->mapToGlobal(QPoint(0, m_add->height())));
}

QStringList ViewTitleBar::viewMenuEntries()
{
    QMenu menu(this);
    fillViewMenu(menu);
    QStringList entries;
    for (QAction* const action : menu.actions())
        if (!action->isSeparator())
            entries << action->text().remove(QLatin1Char('&'));
    return entries;
}

void ViewTitleBar::showViewMenu()
{
    QMenu menu(this);
    fillViewMenu(menu);
    QPoint const anchor = m_menu->mapToGlobal(QPoint(0, m_menu->height()));
    if (isTimelineDock(m_dock))
        timeline_popup::fitToWorkArea(menu, anchor,
            menu.findChild<QMenu*>(timelineCommandOwner, Qt::FindDirectChildrenOnly));
    menu.exec(anchor);
}

void ViewTitleBar::fillViewMenu(QMenu& menu)
{
    // The view's own commands first.
    if (QMenu* const own = m_makeMenu ? m_makeMenu() : nullptr) {
        own->setParent(&menu);      // it goes when this menu goes; its commands stay alive until then
        if (isTimelineDock(m_dock))
            own->setObjectName(timelineCommandOwner);
        menu.addActions(own->actions());
        menu.addSeparator();
    }
    if (m_dock) {
        QAction* const floating = menu.addAction(tr("Float"));
        floating->setCheckable(true);
        floating->setChecked(m_dock->isFloating());
        floating->setStatusTip(m_dock->isFloating() ? tr("Return this view to the workspace") : tr("Open this view in its own window"));
        connect(floating, &QAction::triggered, m_dock, &QDockWidget::setFloating);
        // Its tab's name, as you like it (kept for next time).
        QAction* const rename = menu.addAction(tr("Rename Tab..."));
        rename->setObjectName(QStringLiteral("ViewRenameTab"));
        connect(rename, &QAction::triggered, this, [this] {
            bool ok = false;
            QString const name = QInputDialog::getText(this, tr("Rename Tab"), tr("Enter new tab name:"), QLineEdit::Normal, m_dock->windowTitle(), &ok)
                                     .trimmed();
            if (!ok || name.isEmpty())
                return;
            m_dock->setWindowTitle(name);
            QSettings(QStringLiteral("Eclipse"), QStringLiteral("Eclipse")).setValue(QStringLiteral("viewNames/") + m_dock->objectName(), name);
        });
        connect(menu.addAction(tr("Close View")), &QAction::triggered, m_dock, &QDockWidget::close);
        // Every view in this panel: this one and those tabbed with it.
        QAction* const closeAll = menu.addAction(tr("Close All"));
        closeAll->setObjectName(QStringLiteral("ViewCloseAll"));
        connect(closeAll, &QAction::triggered, this, [this] {
            QList<QDockWidget*> together;
            if (QMainWindow* const window = qobject_cast<QMainWindow*>(m_dock->parentWidget()))
                together = window->tabifiedDockWidgets(m_dock);
            for (QDockWidget* const d : std::as_const(together))
                d->close();
            m_dock->close();
        });
    } else {
        QAction* const floating = menu.addAction(tr("Float"));
        floating->setCheckable(true);
        floating->setChecked(m_floating);
        floating->setStatusTip(m_floating ? tr("Return this view to the workspace") : tr("Open this view in its own window"));
        connect(floating, &QAction::triggered, this, &ViewTitleBar::floatRequested);
        // Among the panels: at a side of the window, or as a tab of the panels on the right; and back.
        QMenu* const dock = menu.addMenu(tr("Dock"));
        dock->setObjectName(QStringLiteral("ViewDockMenu"));
        for (auto const& [label, area, tabbed] : {std::tuple<char const*, int, bool>{QT_TR_NOOP("Dock Left"), int(Qt::LeftDockWidgetArea), false},
                                                  {QT_TR_NOOP("Dock Right"), int(Qt::RightDockWidgetArea), false},
                                                  {QT_TR_NOOP("Dock at Bottom"), int(Qt::BottomDockWidgetArea), false},
                                                  {QT_TR_NOOP("Tab with the Panels on the Right"), int(Qt::RightDockWidgetArea), true}}) {
            QAction* const a = dock->addAction(tr(label));
            a->setCheckable(true);
            a->setChecked(!tabbed && m_docked == area);
            connect(a, &QAction::triggered, this, [this, area, tabbed] { emit dockRequested(area, tabbed); });
        }
        dock->addSeparator();
        QAction* const back = dock->addAction(tr("Back to the Middle"));
        back->setEnabled(m_docked != 0 || m_floating);
        connect(back, &QAction::triggered, this, [this] {
            if (m_floating)
                emit floatRequested(false);
            else
                emit dockRequested(0, false);
        });
        connect(menu.addAction(tr("Close View")), &QAction::triggered, this, &ViewTitleBar::closeRequested);
    }
}
