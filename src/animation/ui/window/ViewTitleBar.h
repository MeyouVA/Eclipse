// Eclipse - the strip across the top of a panel of views: a tab for each view in the panel
// and a button to add a view at the left, and at the right the menu of the view shown and
// a button to close it.
#pragma once

#include "EclipseExport.h"

#include <functional>

#include <QList>
#include <QWidget>

class QDockWidget;
class QHBoxLayout;
class QMainWindow;
class QMenu;
class QToolButton;

class ECLIPSE_UI_API ViewTitleBar : public QWidget {
    Q_OBJECT

public:
    ViewTitleBar(QMainWindow* window, QDockWidget* dock, QList<QDockWidget*> const* all);
    // For the view in the middle of the window, which stays where it is.
    explicit ViewTitleBar(QString const& title, QWidget* parent = nullptr);

    // Fill the existing space beside the tabs without taking room from them.
    void setContextWidget(QWidget* widget);
    // Dock-only contextual utilities before the stretch. Hidden utilities reserve no space.
    void setDockUtility(QToolButton* button);
    void setTitles(QStringList const& titles, int current);
    int currentTitle() const { return m_current; }

    // Shows the tabs of the views that now share the panel.
    void refresh();
    // The names on the tabs, left to right.
    QStringList tabs() const;

    void setViewMenu(std::function<QMenu*()> make) { m_makeMenu = std::move(make); }
    // What the menu button offers, top to bottom (separators left out).
    QStringList viewMenuEntries();
    // For the view in the middle: whether it is out in a window of its own just now (the tick beside Float).
    void setFloating(bool floating) { m_floating = floating; }
    // ... or docked among the panels (on which side; Qt::NoDockWidgetArea: not).
    void setDocked(int area) { m_docked = area; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void titleChosen(int index);
    // The view in the middle is asked out into a window of its own (or back), or to be closed.
    void floatRequested(bool floating);
    void closeRequested();
    void dockRequested(int area, bool tabbed);

public:
    // The view's menu: its own commands, then floating, docking, renaming and closing.
    QMenu* fillViewMenu(QMenu& menu);

private:
    void build();
    QToolButton* makeTab();
    void chooseTab(int index, bool focus);
    void focusCurrentTab();
    void updateTabWidths();
    void showTabPicker();
    void showTabActions(QDockWidget& dock, QPoint anchor, bool followKeyboardMove);
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showAddMenu();
    void showViewMenu();
    std::function<QMenu*()> m_makeMenu;

    QMainWindow* m_window = nullptr;
    QDockWidget* m_dock = nullptr;
    QList<QDockWidget*> const* m_all = nullptr;
    QStringList m_titles;
    int m_current = 0;
    bool m_floating = false;
    int m_docked = 0;
    QHBoxLayout* m_tabs = nullptr;
    QList<QDockWidget*> m_tabDocks;
    QToolButton* m_close = nullptr;
    QToolButton* m_add = nullptr;
    QToolButton* m_menu = nullptr;
    QToolButton* m_tabOverflow = nullptr;
    QList<QToolButton*> m_dockUtilities;
};
