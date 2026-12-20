// Eclipse - the Objects view: the things of the current drawing as a list of their own, to show, hide, lock, name and stack.
#pragma once

#include "EclipseExport.h"
#include "model/scene/DrawingObjects.h"

#include <QIcon>
#include <QPointer>
#include <QSet>
#include <QWidget>

#include <functional>

class Canvas;
class QAction;
class QLabel;
class QMenu;
class QTreeWidget;
class QTreeWidgetItem;

class ECLIPSE_CANVAS_API ObjectsPanel : public QWidget {
    Q_OBJECT

public:
    enum class HeadingWidth { Natural, FitPanel };
    explicit ObjectsPanel(QWidget* parent = nullptr);
    ObjectsPanel(QWidget* parent, HeadingWidth width);
    // The view whose current drawing is listed and whose selection follows the list.
    void setCanvas(Canvas* canvas);
    void setOtherTextView(std::function<Canvas const*()> view) { m_otherTextView = std::move(view); }
    Canvas* canvas() const;
    QTreeWidget* list() const { return m_list; }
    // The things of the rows chosen (a group or a sheet stands for all it holds).
    QVector<DrawingObjects::Ref> chosen() const;
    void populateMenu(QMenu* menu);
    void refresh();

    void setChosenHidden(bool hidden);
    void setChosenLocked(bool locked);
    void showOnlyChosen();
    void showAll();
    void renameChosen();
    void groupChosen();
    void ungroupChosen();
    // Up (positive) or down the stack of its sheet, a step at a time; kToFront / kToBack go all the way.
    void moveChosen(int steps);
    void deleteChosen();
    static constexpr int kToFront = 1 << 20;
    static constexpr int kToBack = -(1 << 20);

signals:
    void message(QString const& text);

protected:
    void showEvent(QShowEvent* event) override;

private:
    enum Role { RowRole = Qt::UserRole, SheetRole, GroupRole, KindRole, IndexRole, KeyRole };
    enum Row { SheetRow, GroupRow, ObjectRow };
    enum Column { VisibleColumn, LockColumn, NameColumn };

    void scheduleRefresh();
    void rebuild();
    void setDrawingHeading(QString const& text);
    // The rows of what the view has selected; rows of `kept` that cannot be picked there stay chosen.
    void syncFromCanvas(QVector<DrawingObjects::Ref> const& kept, bool reveal = true);
    void pushSelection();
    void updateActions();
    Drawing const* drawing() const;
    bool rowsMatchDrawing() const;
    QVector<DrawingObjects::Ref> refsOf(QTreeWidgetItem const* item) const;
    QTreeWidgetItem* rowOf(DrawingObjects::Ref const& ref) const;
    QIcon thumbnail(Drawing const& drawing, DrawingObjects::Ref const& ref) const;
    void describeFlags(QTreeWidgetItem* item) const;
    void flagChanged(QTreeWidgetItem* item, int column);
    void showOnly(QVector<DrawingObjects::Ref> const& refs);
    void dropped(QList<QTreeWidgetItem*> const& dragged, QTreeWidgetItem* target, int position);
    // One step of undo on the current drawing; false (nothing done) when it cannot be changed or `change` changes nothing.
    bool edit(QString const& text, std::function<bool(Drawing&)> const& change);
    bool editFlags(QString const& text, std::function<bool(Drawing&)> const& change);

    QPointer<Canvas> m_canvas;
    std::function<Canvas const*()> m_otherTextView;
    QTreeWidget* m_list;
    QLabel* m_heading;
    QAction* m_group = nullptr;
    QAction* m_ungroup = nullptr;
    QAction* m_up = nullptr;
    QAction* m_down = nullptr;
    QAction* m_delete = nullptr;
    QList<QMetaObject::Connection> m_connections;
    QSet<QString> m_collapsed;
    bool m_syncing = false;
    bool m_dirty = true;
    bool m_scheduled = false;
};
