#include "animation/ui/window/ViewTitleBar.h"
#include "actions/theme/Theme.h"
#include "animation/ui/window/WorkAreaPopup.h"

#include <algorithm>

#include <QStylePainter>
#include <QActionGroup>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QScopedValueRollback>
#include <QSet>
#include <QSettings>
#include <QStyleOptionToolButton>
#include <QTextBoundaryFinder>

#include <tuple>
#include <QToolButton>

namespace {
QString const timelineCommandOwner = QStringLiteral("TimelineOptionsCommandOwner");

bool isTimelineDock(QDockWidget const* dock)
{
    return dock && dock->objectName() == QLatin1String("TimelineDock");
}


enum class DockMenuScope { Header, Tab };

struct DockTabResult {
    QPointer<QDockWidget> moved;
    QPointer<QDockWidget> redocked;
    QPointer<QDockWidget> floated;
    bool closedWithKeyboard = false;
};

QAction* appendDockActions(QMenu& menu, ViewTitleBar& owner, QDockWidget& dock, DockMenuScope scope,
                       DockTabResult* result = nullptr)
{
    bool const inTab = scope == DockMenuScope::Tab;
    bool const floatView = !dock.isFloating();
    QString const floatLabel = inTab ? (floatView ? ViewTitleBar::tr("Float View") : ViewTitleBar::tr("Dock View"))
                                     : ViewTitleBar::tr("Float");
    QAction* const floating = menu.addAction(floatLabel);
    floating->setObjectName(QStringLiteral("ViewFloatDock"));
    floating->setStatusTip(floatView ? ViewTitleBar::tr("Open this view in its own window")
                                     : ViewTitleBar::tr("Return this view to the workspace"));
    if (inTab) {
        floating->setEnabled(!floatView || dock.features().testFlag(QDockWidget::DockWidgetFloatable));
        QPointer<QDockWidget> const previous = qobject_cast<QDockWidget*>(owner.parentWidget());
        QObject::connect(floating, &QAction::triggered, &dock, [target = &dock, floatView, previous, result] {
            bool const changesWindow = floatView != target->isFloating();
            bool const canTrack = result && changesWindow && (!floatView
                || (!target->isHidden() && target->features().testFlag(QDockWidget::DockWidgetFloatable)));
            QPointer<QDockWidget> const changed = canTrack ? target : nullptr;
            bool const fromBackground = floatView && previous && previous != target;
            // Qt parks inactive widgets off-screen; Float needs the current native tab geometry.
            if (fromBackground)
                target->raise();
            target->setFloating(floatView);
            // Keep the remaining group's former tab, without changing which window has focus.
            if (fromBackground && previous && !previous->isHidden() && !previous->isFloating())
                previous->raise();
            if (changed && changed->isFloating() == floatView)
                (floatView ? result->floated : result->redocked) = changed;
        });
    } else {
        floating->setCheckable(true);
        floating->setChecked(!floatView);
        QObject::connect(floating, &QAction::triggered, &dock, &QDockWidget::setFloating);
    }

    // Relabel the dock itself, not a tab index or a visible title, which can change while a menu is open.
    QAction* const rename = menu.addAction(ViewTitleBar::tr("Rename Tab..."));
    rename->setObjectName(QStringLiteral("ViewRenameTab"));
    QObject::connect(rename, &QAction::triggered, &owner, [&owner, target = QPointer<QDockWidget>(&dock)] {
        if (!target)
            return;
        bool ok = false;
        QString const name = QInputDialog::getText(&owner, ViewTitleBar::tr("Rename Tab"), ViewTitleBar::tr("Enter new tab name:"),
                                                   QLineEdit::Normal, target->windowTitle(), &ok).trimmed();
        if (!ok || name.isEmpty() || !target)
            return;
        QString const id = target->objectName();
        target->setWindowTitle(name);
        QSettings(QStringLiteral("Eclipse"), QStringLiteral("Eclipse")).setValue(QStringLiteral("viewNames/") + id, name);
    });

    QAction* const close = menu.addAction(ViewTitleBar::tr("Close View"));
    close->setObjectName(QStringLiteral("ViewClose"));
    if (inTab)
        close->setEnabled(dock.features().testFlag(QDockWidget::DockWidgetClosable));
    QObject::connect(close, &QAction::triggered, &dock, &QDockWidget::close);
    return close;
}

// Use the same native operation for the destination's Add View and the source's Move.
void transferDockTab(QMainWindow& window, QDockWidget& destination, QDockWidget& source)
{
    source.setFloating(false);
    window.tabifyDockWidget(&destination, &source);
    source.show();
    source.raise();
}

struct TabPlace {
    QPointer<QDockWidget> dock;
    QList<QPointer<QDockWidget>> peers;
    Qt::DockWidgetArea area = Qt::NoDockWidgetArea;
    bool floating = false;
};

TabPlace tabPlace(QMainWindow const& window, QDockWidget& dock)
{
    TabPlace place;
    place.dock = &dock;
    place.area = window.dockWidgetArea(&dock);
    place.floating = dock.isFloating();
    for (QDockWidget* const peer : window.tabifiedDockWidgets(&dock))
        place.peers << peer;
    return place;
}

bool sameTabPlace(QMainWindow const& window, TabPlace const& place)
{
    if (!place.dock || place.dock->parentWidget() != &window || place.dock->isFloating() != place.floating
        || window.dockWidgetArea(place.dock) != place.area)
        return false;
    auto const peers = window.tabifiedDockWidgets(place.dock);
    return peers.size() == place.peers.size() && std::all_of(place.peers.cbegin(), place.peers.cend(),
        [&peers](QPointer<QDockWidget> const& p) { return p && peers.contains(p); });
}

bool canMoveTab(QMainWindow const& window, QDockWidget& source)
{
    return source.parentWidget() == &window && source.isVisible()
        && source.features().testFlag(QDockWidget::DockWidgetMovable)
        && (source.isFloating() || window.dockWidgetArea(&source) != Qt::NoDockWidgetArea);
}

bool isMoveDestination(QMainWindow const& window, QDockWidget& source, QDockWidget& destination)
{
    auto const area = window.dockWidgetArea(&destination);
    return &source != &destination && destination.parentWidget() == &window && destination.isVisible()
        && !destination.isFloating() && !destination.visibleRegion().isEmpty() && area != Qt::NoDockWidgetArea
        && source.allowedAreas().testFlag(area) && !window.tabifiedDockWidgets(&destination).contains(&source)
        && !window.tabifiedDockWidgets(&source).contains(&destination);
}

QString dockAreaName(Qt::DockWidgetArea area)
{
    switch (area) {
    case Qt::LeftDockWidgetArea: return ViewTitleBar::tr("Left");
    case Qt::RightDockWidgetArea: return ViewTitleBar::tr("Right");
    case Qt::TopDockWidgetArea: return ViewTitleBar::tr("Top");
    case Qt::BottomDockWidgetArea: return ViewTitleBar::tr("Bottom");
    default: return {};
    }
}

void appendMoveGroups(QMenu& menu, QMainWindow& window, QList<QDockWidget*> const& panels, QDockWidget& source,
                      QPointer<QDockWidget>* moved = nullptr)
{
    if (!panels.contains(&source) || !canMoveTab(window, source))
        return;
    QList<TabPlace> destinations;
    QSet<QDockWidget*> grouped;
    for (QDockWidget* const dock : panels) {
        if (grouped.contains(dock) || !isMoveDestination(window, source, *dock))
            continue;
        auto const place = tabPlace(window, *dock);
        // A standard tab can share a dock with a special host, such as the Camera.
        // That is not an ordinary panel destination, even when the standard tab is in front.
        if (std::any_of(place.peers.cbegin(), place.peers.cend(),
                        [&panels](QPointer<QDockWidget> const& peer) { return !panels.contains(peer); }))
            continue;
        grouped.insert(dock);
        for (auto const& peer : place.peers)
            grouped.insert(peer);
        destinations << place;
    }
    if (destinations.isEmpty())
        return;
    std::stable_sort(destinations.begin(), destinations.end(),
                     [](TabPlace const& a, TabPlace const& b) { return a.area < b.area; });

    auto* const choices = new QMenu(ViewTitleBar::tr("Move to Tab Group"), &menu);
    choices->setObjectName(QStringLiteral("ViewMoveTabGroupMenu"));
    QAction* before = nullptr;
    for (QAction* const a : menu.actions())
        if (a->objectName() == QLatin1String("ViewRenameTab")) {
            before = a;
            break;
        }
    menu.insertMenu(before, choices)->setObjectName(QStringLiteral("ViewMoveTabGroup"));

    auto labelFor = [](TabPlace const& place) {
        return ViewTitleBar::tr("%1 (%2)").arg(place.dock->windowTitle(), dockAreaName(place.area));
    };
    QHash<QString, int> occurrences;
    for (auto const& place : std::as_const(destinations))
        ++occurrences[labelFor(place)];
    QSet<QString> labels;
    TabPlace const sourceBefore = tabPlace(window, source);
    int position = 0;
    for (auto const& destination : std::as_const(destinations)) {
        ++position;
        QString label = labelFor(destination);
        if (occurrences.value(label) > 1) {
            QString const detail = destination.dock->property("defaultPanelTitle").toString();
            if (!detail.isEmpty())
                label = ViewTitleBar::tr("%1 (%2, %3)").arg(destination.dock->windowTitle(), dockAreaName(destination.area), detail);
            if (detail.isEmpty() || labels.contains(label))
                label = ViewTitleBar::tr("%1, group %2").arg(label).arg(position);
        }
        labels.insert(label);
        label.replace(QLatin1Char('&'), QStringLiteral("&&"));
        QAction* const action = choices->addAction(label);
        action->setObjectName(QStringLiteral("ViewMoveTarget_") + destination.dock->objectName());
        QObject::connect(action, &QAction::triggered, choices,
                         [main = QPointer<QMainWindow>(&window), sourceBefore, destination, moved] {
            if (!main || !sameTabPlace(*main, sourceBefore) || !sameTabPlace(*main, destination)
                || !canMoveTab(*main, *sourceBefore.dock) || !isMoveDestination(*main, *sourceBefore.dock, *destination.dock))
                return;
            transferDockTab(*main, *destination.dock, *sourceBefore.dock);
            if (moved && main && destination.dock && sourceBefore.dock
                && main->tabifiedDockWidgets(destination.dock).contains(sourceBefore.dock))
                *moved = sourceBefore.dock;
        });
    }
}

class DockTabActionMenu final : public QMenu {
public:
    using QMenu::QMenu;
    bool confirmingWithKeyboard() const { return m_confirmingWithKeyboard; }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        auto const key = event->key();
        QScopedValueRollback const confirming(m_confirmingWithKeyboard, !event->isAutoRepeat()
            && (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space));
        QMenu::keyPressEvent(event);
    }

private:
    bool m_confirmingWithKeyboard = false;
};

DockTabResult showDockTabMenu(ViewTitleBar& owner, QDockWidget& dock, QPoint anchor,
                             QMainWindow& window, QList<QDockWidget*> const& panels)
{
    DockTabResult result;
    DockTabActionMenu menu(&owner);
    menu.setObjectName(QStringLiteral("ViewTabContextMenu"));
    menu.setAccessibleName(ViewTitleBar::tr("%1 tab options").arg(dock.windowTitle()));
    QString title = dock.windowTitle();
    title.replace(QLatin1Char('&'), QStringLiteral("&&"));
    QAction* const heading = menu.addAction(title);
    heading->setObjectName(QStringLiteral("ViewTabContextTitle"));
    heading->setEnabled(false);
    menu.addSeparator();
    auto* const close = appendDockActions(menu, owner, dock, DockMenuScope::Tab, &result);
    QObject::connect(close, &QAction::triggered, &menu, [&result, &menu] {
        result.closedWithKeyboard = menu.confirmingWithKeyboard();
    });
    appendMoveGroups(menu, window, panels, dock, &result.moved);
    menu.exec(anchor);
    return result;
}


bool dockContextKey(QKeyEvent const& key)
{
    return (key.key() == Qt::Key_Menu && key.modifiers() == Qt::NoModifier)
        || (key.key() == Qt::Key_F10 && key.modifiers() == Qt::ShiftModifier);
}

// A row chooses a dock by identity. Its own context menu leaves selection alone.
class DockTabsMenu final : public QMenu {
public:
    using QMenu::QMenu;

    void bind(QAction* action, QDockWidget* dock) { m_docks.insert(action, dock); }
    QDockWidget* dockFor(QAction* action) const { return m_docks.value(action); }
    QDockWidget* contextDock() const { return m_contextDock; }
    QPoint contextAnchor() const { return m_anchor; }
    bool keyboardContext() const { return m_keyboardContext; }

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && dockContextKey(*static_cast<QKeyEvent*>(event))) {
            event->accept();
            return true;
        }
        return QMenu::event(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (dockContextKey(*event)) {
            event->accept();
            if (QAction* const active = activeAction(); active && !event->isAutoRepeat())
                requestContext(active, mapToGlobal(actionGeometry(active).bottomLeft()), true);
            return;
        }
        QMenu::keyPressEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::RightButton) {
            // A normal menu can select an item on right-click; here that opens the panel's actions.
            event->accept();
            return;
        }
        QMenu::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::RightButton) {
            event->accept();
            requestContext(actionAt(event->position().toPoint()), event->globalPosition().toPoint(), false);
            return;
        }
        QMenu::mouseReleaseEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent* event) override
    {
        event->accept();
        if (event->reason() != QContextMenuEvent::Mouse)
            if (QAction* const active = activeAction())
                requestContext(active, mapToGlobal(actionGeometry(active).bottomLeft()), event->reason() == QContextMenuEvent::Keyboard);
    }

private:
    void requestContext(QAction* action, QPoint anchor, bool keyboard)
    {
        if (QDockWidget* const dock = dockFor(action)) {
            m_contextDock = dock;
            m_anchor = anchor;
            m_keyboardContext = keyboard;
            close();
        }
    }

    QHash<QAction*, QPointer<QDockWidget>> m_docks;
    QPointer<QDockWidget> m_contextDock;
    QPoint m_anchor;
    bool m_keyboardContext = false;
};

void distinguishPanelMenuLabel(QString& label, QString const& name, QHash<QString, int> const& names, QSet<QString> const& used)
{
    QString const preferred = label;
    for (int n = 2; used.contains(label) || (label != name && names.contains(label)); ++n)
        label = ViewTitleBar::tr("%1, panel %2").arg(preferred).arg(n);
}

int readableTabWidth(QToolButton const& button, int preferred)
{
    QString const text = button.text();
    QTextBoundaryFinder letters(QTextBoundaryFinder::Grapheme, text);
    int end = 0;
    for (int i = 0; i < 3; ++i) {
        end = letters.toNextBoundary();
        if (end < 0 || end >= text.size())
            return preferred;
    }
    QFontMetrics const font = button.fontMetrics();
    int const chrome = qMax(0, preferred - font.horizontalAdvance(text));
    return qMin(preferred, chrome + font.horizontalAdvance(text.left(end) + QChar(0x2026)));
}

// Selection follows the active view, not repeated presses on its button.
class ViewTabButton final : public QToolButton {
public:
    ViewTabButton(QWidget* parent, bool literalLabel) : QToolButton(parent), m_literalLabel(literalLabel) {}
    QSize sizeHint() const override
    {
        QSize size = QToolButton::sizeHint();
        QString const label = text();
        if (m_literalLabel && label.contains(u'&')) {
            // Qt measures the raw label as a mnemonic; reserve the width of its literal glyphs.
            QFontMetrics const metrics = fontMetrics();
            size.rwidth() += metrics.size(Qt::TextSingleLine, label).width()
                - metrics.size(Qt::TextShowMnemonic | Qt::TextSingleLine, label).width();
        }
        return size;
    }
protected:
    void initStyleOption(QStyleOptionToolButton* option) const override
    {
        QToolButton::initStyleOption(option);
        if (m_literalLabel)
            option->text.replace(u'&', QStringLiteral("&&"));
    }
    void paintEvent(QPaintEvent*) override
    {
        // (Shortened at its end when there is no room: the style would take the middle out.)
        QStyleOptionToolButton option;
        initStyleOption(&option);
        int const room = width() - std::max(0, sizeHint().width() - fontMetrics().horizontalAdvance(text()));
        option.text = fontMetrics().elidedText(option.text, Qt::ElideRight, room);
        QStylePainter(this).drawComplexControl(QStyle::CC_ToolButton, option);
    }
    void nextCheckState() override {}
private:
    bool const m_literalLabel;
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
    auto button = [this](char const* name, QString const& text, QString const& tip, char const* face) {
        QToolButton* const b = new QToolButton(this);
        b->setObjectName(QLatin1String(name));
        b->setProperty("viewUtility", true);
        b->setText(text);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::TabFocus);  // clicking a header need not take focus from the drawing
        b->setFixedSize(20, 20);
        if (face)
            Theme::face(*b, face, 14);
        return b;
    };
    // The tabs first, then a button that adds one; what the view itself offers stands at the far end.
    m_menu = button("ViewMenuButton", QString(QChar(0x2026)), tr("View options"), "misc/more");
    QHBoxLayout* const layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 3, 4, 0);
    layout->setSpacing(2);
    m_tabs = new QHBoxLayout;
    m_tabs->setContentsMargins(0, 0, 0, 0);
    m_tabs->setSpacing(1);
    if (m_dock) {
        auto* const row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(1);
        row->addLayout(m_tabs);
        m_tabOverflow = button("ViewTabOverflowButton", {}, tr("Choose a panel tab"), nullptr);
        m_tabOverflow->setFixedWidth(33);
        m_tabOverflow->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_tabOverflow->setArrowType(Qt::DownArrow);
        m_tabOverflow->setAccessibleDescription(tr("Choose a panel. Right-click or press Menu on a name for its actions."));
        m_tabOverflow->hide();
        row->addWidget(m_tabOverflow);
        layout->addLayout(row);
        connect(m_tabOverflow, &QToolButton::clicked, this, [this] { showTabPicker(); });
    } else {
        layout->addLayout(m_tabs);
    }
    connect(m_menu, &QToolButton::clicked, this, [this] { showViewMenu(); });
    m_close = button("ViewCloseButton", QString(QChar(0x00d7)), tr("Close View"), "misc/close");
    if (m_dock) {
        m_add = button("ViewAddButton", QStringLiteral("+"), tr("Add View"), "misc/add");
        layout->addWidget(m_add);
        connect(m_add, &QToolButton::clicked, this, [this] { showAddMenu(); });
        connect(m_close, &QToolButton::clicked, m_dock, &QDockWidget::close);
    } else {
        connect(m_close, &QToolButton::clicked, this, &ViewTitleBar::closeRequested);
    }
    layout->addStretch(1);
    layout->addWidget(m_menu);
    layout->addWidget(m_close);
}

void ViewTitleBar::setContextWidget(QWidget* widget)
{
    auto* row = static_cast<QHBoxLayout*>(layout());
    int const index = row->indexOf(m_menu) - 1;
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

void ViewTitleBar::setDockUtility(QToolButton* button)
{
    if (!m_dock || m_dockUtilities.contains(button))
        return;
    auto* const before = m_dockUtilities.isEmpty() ? m_add : m_dockUtilities.last();
    auto* const row = static_cast<QHBoxLayout*>(layout());
    row->insertWidget(row->indexOf(m_menu), button);
    m_dockUtilities.append(button);
    QWidget::setTabOrder(before, button);
    QWidget::setTabOrder(button, m_menu);
}

QToolButton* ViewTitleBar::makeTab()
{
    auto* const b = new ViewTabButton(this, m_dock != nullptr);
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
        if (dock && !b->shortcut().isEmpty())
            b->setShortcut(QKeySequence());
        b->setProperty("current", active);
        if (active && !b->isChecked())
            newTabStop = b;
        b->setChecked(active);
        b->setFocusPolicy(active ? Qt::TabFocus : Qt::NoFocus);
        b->setAccessibleName(title);
        b->setAccessibleDescription(dock ? tr("Use Left or Right to switch views. Press Menu or Shift+F10 for tab actions.")
                                         : tr("Use the Left and Right arrow keys to switch views."));
        b->setToolTip((dock ? tr("%1: right-click for tab actions, or use Left and Right to switch views")
                            : tr("%1: use Left or Right to switch views")).arg(title));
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
        QList<QToolButton*> order{newTabStop};
        if (m_tabOverflow)
            order << m_tabOverflow << m_add;
        order << m_dockUtilities << m_menu << m_close;
        for (qsizetype i = 1; i < order.size(); ++i)
            QWidget::setTabOrder(order[i - 1], order[i]);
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
    updateTabWidths();
}

void ViewTitleBar::updateTabWidths()
{
    if (!m_tabOverflow)
        return;
    int const count = int(m_tabs->count());
    QList<int> preferred;
    int readable = 0;
    for (int i = 0; i < count; ++i)
        if (auto* const tab = qobject_cast<QToolButton*>(m_tabs->itemAt(i)->widget())) {
            int const width = tab->sizeHint().width();
            preferred << width;
            readable = qMax(readable, readableTabWidth(*tab, width));
        }

    // Qt shrinks siblings towards a shared width. Keep the native direct strip when
    // that still leaves each label readable, including short tabs beside longer ones.
    QMargins const margins = layout()->contentsMargins();
    int utility = 0;
    for (auto* button : std::as_const(m_dockUtilities))
        if (!button->isHidden())
            utility += button->sizeHint().expandedTo(button->minimumSize()).boundedTo(button->maximumSize()).width() + layout()->spacing();
    int const available = width() - margins.left() - margins.right() - m_menu->width() - m_add->width()
        - m_close->width() - 3 * layout()->spacing() - utility;
    int const remaining = available - m_tabOverflow->width() - 1;
    int full = qMax(0, count - 1) * m_tabs->spacing();
    for (int width : std::as_const(preferred))
        full += qMin(width, readable);
    bool const compact = count > 1 && full > available && remaining >= m_tabOverflow->height();

    bool const returnFocus = !compact && m_tabOverflow->hasFocus();
    m_tabOverflow->setVisible(compact);
    if (compact) {
        m_tabOverflow->setText(QString::number(count));
        m_tabOverflow->setAccessibleName(tr("Panel tabs (%1)").arg(count));
    }
    // The tab in front shows its whole name when the others stay readable beside it.
    QList<int> least;
    int needed = qMax(0, count - 1) * m_tabs->spacing();
    for (int i = 0; i < count; ++i)
        if (auto const* const tab = qobject_cast<QToolButton*>(m_tabs->itemAt(i)->widget())) {
            int const width = tab->sizeHint().width();
            least << (tab->isChecked() ? width : qMin(width, readableTabWidth(*tab, width)));
            needed += least.last();
        } else {
            least << 0;
        }
    bool const room = !compact && needed <= available;
    for (int i = 0; i < count; ++i)
        if (auto* const tab = qobject_cast<QToolButton*>(m_tabs->itemAt(i)->widget())) {
            bool const show = !compact || tab->isChecked();
            tab->setMinimumWidth(room ? least[i] : 0);
            tab->setMaximumWidth(compact && show ? remaining : QWIDGETSIZE_MAX);
            if (tab->isHidden() == show)
                tab->setVisible(show);
        }
    if (returnFocus)
        focusCurrentTab();
}

void ViewTitleBar::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateTabWidths();
}

void ViewTitleBar::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        updateTabWidths();
}

void ViewTitleBar::showTabPicker()
{
    if (!m_tabOverflow || m_tabOverflow->isHidden())
        return;
    bool const focus = m_tabOverflow->hasFocus() || m_tabs->indexOf(QApplication::focusWidget()) >= 0;
    DockTabsMenu menu(this);
    menu.setObjectName(QStringLiteral("ViewTabOverflowMenu"));
    menu.setAccessibleName(tr("Panel tabs"));
    menu.setToolTipsVisible(true);
    menu.setStyleSheet(QStringLiteral("QMenu#ViewTabOverflowMenu { menu-scrollable: 1; }"));
    auto* const group = new QActionGroup(&menu);
    QHash<QString, int> occurrences;
    for (QDockWidget const* dock : std::as_const(m_tabDocks))
        ++occurrences[dock->windowTitle()];
    QSet<QString> labels;
    int position = 0;
    for (QDockWidget* const dock : std::as_const(m_tabDocks)) {
        ++position;
        QString const name = dock->windowTitle();
        QString title = name;
        if (occurrences.value(name) > 1) {
            QString detail = dock->property("defaultPanelTitle").toString();
            if (detail.isEmpty())
                detail = tr("Tab %1").arg(position);
            title = tr("%1 (%2)").arg(name, detail);
            distinguishPanelMenuLabel(title, name, occurrences, labels);
        }
        labels.insert(title);
        title.replace(QLatin1Char('&'), QStringLiteral("&&"));
        QAction* const action = menu.addAction(title);
        action->setCheckable(true);
        group->addAction(action);
        action->setChecked(dock == m_dock);
        action->setToolTip(tr("Right-click or press Menu for this panel's actions"));
        menu.bind(action, dock);
    }
    QAction* const picked = menu.exec(m_tabOverflow->mapToGlobal(QPoint(0, m_tabOverflow->height())));
    if (QDockWidget* const dock = menu.contextDock()) {
        if (m_tabDocks.contains(dock) && !dock->isHidden())
            showTabActions(*dock, menu.contextAnchor(), focus && menu.keyboardContext());
    } else if (QDockWidget* const chosen = menu.dockFor(picked)) {
        chooseTab(m_tabDocks.indexOf(chosen), focus);
    }
}

void ViewTitleBar::showTabActions(QDockWidget& dock, QPoint anchor, bool followKeyboardMove)
{
    TabPlace const formerGroup = followKeyboardMove && &dock == m_dock && !dock.isFloating()
        ? tabPlace(*m_window, dock) : TabPlace{};
    auto const result = showDockTabMenu(*this, dock, anchor, *m_window, *m_all);
    if (!followKeyboardMove)
        return; // Pointer menus do not take over an active editor.

    if (result.closedWithKeyboard) {
        // Native Close chooses the surviving front. If Qt lands on that view's
        // Options button, stay in the tab strip for the next navigation key.
        if (!formerGroup.dock || !formerGroup.dock->isHidden() || QApplication::activeWindow() != m_window
            || QApplication::activePopupWidget() || QApplication::activeModalWidget())
            return;
        auto const surviving = [this, &formerGroup](QDockWidget* peer) {
            return peer && !peer->isHidden() && !peer->isFloating() && peer->parentWidget() == m_window
                && m_window->dockWidgetArea(peer) == formerGroup.area;
        };
        QList<QDockWidget*> remaining;
        for (auto const& peer : formerGroup.peers) {
            if (!surviving(peer))
                continue;
            // A special host such as Camera has its own title and tab policy.
            if (!m_all->contains(peer))
                return;
            remaining << peer;
        }
        if (remaining.size() < 2)
            return;
        for (auto* peer : std::as_const(remaining)) {
            auto* const title = qobject_cast<ViewTitleBar*>(peer->titleBarWidget());
            if (!title || !peer->isVisible() || peer->visibleRegion().isEmpty()
                || QApplication::focusWidget() != title->m_menu)
                continue;
            auto peers = m_window->tabifiedDockWidgets(peer);
            peers.removeIf([&surviving](QDockWidget* member) { return !surviving(member); });
            if (peers.size() + 1 == remaining.size()
                && std::all_of(peers.cbegin(), peers.cend(), [&remaining](QDockWidget* member) { return remaining.contains(member); }))
                title->focusCurrentTab();
            break;
        }
        return;
    }

    auto const destination = result.redocked ? result.redocked : (result.floated ? result.floated : result.moved);
    if (!destination || destination->isHidden())
        return;
    if (result.redocked) {
        if (destination->isFloating() || destination->parentWidget() != m_window
            || m_window->dockWidgetArea(destination) == Qt::NoDockWidgetArea)
            return;
        // Qt otherwise shows the old group's tab, not the panel being docked.
        // Remember the returning tab's focus even if the floating window lost
        // native activation. Leave activation of the workspace to Qt.
        destination->raise();
    } else if (result.floated) {
        // Keep the title commands within reach after keyboard Float. Tab still
        // follows the normal title-to-content order; Qt handles window activation.
        if (!destination->isFloating())
            return;
    } else if (destination->window() != QApplication::activeWindow()) {
        return;
    }
    if (destination && destination->isVisible() && !destination->visibleRegion().isEmpty())
        if (auto* const bar = qobject_cast<ViewTitleBar*>(destination->titleBarWidget()))
            bar->focusCurrentTab();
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
    bool const contextEvent = event->type() == QEvent::ContextMenu;
    bool const keyEvent = event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress;
    if (!contextEvent && !keyEvent)
        return QWidget::eventFilter(watched, event);
    auto* const button = qobject_cast<QWidget*>(watched);
    int const tab = m_tabs->indexOf(button);
    if (QDockWidget* const dock = m_dock && tab >= 0 ? m_tabDocks.value(tab) : nullptr) {
        if (contextEvent) {
            auto const* const context = static_cast<QContextMenuEvent const*>(event);
            QPoint const anchor = context->reason() == QContextMenuEvent::Mouse ? context->globalPos()
                                                                               : button->mapToGlobal(QPoint(0, button->height()));
            event->accept();
            showTabActions(*dock, anchor, context->reason() == QContextMenuEvent::Keyboard && button->hasFocus());
            return true;
        }
        if (keyEvent) {
            auto const* const key = static_cast<QKeyEvent const*>(event);
            if (dockContextKey(*key)) {
                event->accept();
                if (event->type() == QEvent::KeyPress && !key->isAutoRepeat())
                    showTabActions(*dock, button->mapToGlobal(QPoint(0, button->height())), button->hasFocus());
                return true;
            }
        }
    }
    if (keyEvent && m_tabs->count() > 1) {
        auto* key = static_cast<QKeyEvent*>(event);
        int const i = tab;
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
    QList<QDockWidget*> candidates;
    QHash<QString, int> occurrences;
    for (QDockWidget* const d : *m_all) {
        if (d == m_dock || (together.contains(d) && !d->isHidden()))
            continue;
        candidates << d;
        ++occurrences[d->windowTitle()];
    }
    QSet<QString> labels;
    for (QDockWidget* const d : std::as_const(candidates)) {
        QString const name = d->windowTitle();
        QString label = name;
        if (occurrences.value(name) > 1) {
            QString const original = d->property("defaultPanelTitle").toString();
            if (!original.isEmpty() && original != name)
                label = tr("%1 (%2)").arg(name, original);
            distinguishPanelMenuLabel(label, name, occurrences, labels);
        }
        labels.insert(label);
        label.replace(u'&', QStringLiteral("&&"));
        connect(menu.addAction(label), &QAction::triggered, this, [this, d] {
            transferDockTab(*m_window, *m_dock, *d);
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
    QMenu* const commandOwner = fillViewMenu(menu);
    QPoint const anchor = m_menu->mapToGlobal(QPoint(0, m_menu->height()));
    if (isTimelineDock(m_dock))
        work_area_popup::fitToWorkArea(menu, anchor, QStringLiteral("TimelineContextPopup"), commandOwner);
    else if (objectName() == QLatin1String("CameraTitleBar")) {
        // Keep the copied command carrier from covering the interactive Options menu.
        if (commandOwner)
            commandOwner->hide();
        work_area_popup::fitToWorkArea(menu, anchor, QStringLiteral("CameraOptionsPopup"), nullptr,
                                      work_area_popup::Overflow::UnreachableCommand);
    }
    menu.exec(anchor);
}

QMenu* ViewTitleBar::fillViewMenu(QMenu& menu)
{
    // The view's own commands first.
    QMenu* const own = m_makeMenu ? m_makeMenu() : nullptr;
    if (own) {
        own->setParent(&menu);      // it goes when this menu goes; its commands stay alive until then
        if (isTimelineDock(m_dock))
            own->setObjectName(timelineCommandOwner);
        menu.addActions(own->actions());
        menu.addSeparator();
    }
    if (m_dock) {
        appendDockActions(menu, *this, *m_dock, DockMenuScope::Header);
        if (m_dock->isFloating())
            appendMoveGroups(menu, *m_window, *m_all, *m_dock);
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
    return own;
}
