// Eclipse - search for an Animation tool or bring a view forward.
#include "animation/ui/window/MainWindow.h"
#include "actions/manager/ActionManager.h"
#include "animation/ui/timeline/Timeline.h"
#include "canvas/Canvas.h"
#include "canvas/ObjectsPanel.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHeaderView>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

namespace {

struct Match {
    QString name;
    QString type;
    QIcon icon;
    QKeySequence shortcut;
    std::function<void()> choose;
};

QString withoutMnemonic(QString const& text)
{
    QString name;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] != QLatin1Char('&'))
            name += text[i];
        else if (i + 1 < text.size() && text[i + 1] == QLatin1Char('&'))
            name += text[++i];
    }
    return name;
}

class ElidedResultNameHelp final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    bool helpEvent(QHelpEvent* event, QAbstractItemView* view, QStyleOptionViewItem const& option,
                   QModelIndex const& index) override
    {
        if (event && event->type() == QEvent::ToolTip && sizeHint(option, index).width() <= option.rect.width())
            return false;
        return QStyledItemDelegate::helpEvent(event, view, option, index);
    }
};

class ResultKeys final : public QObject {
public:
    ResultKeys(QLineEdit* filter, QTreeWidget* results) : QObject(filter), m_results(results)
    {
        filter->installEventFilter(this);
    }

private:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() != QEvent::KeyPress)
            return QObject::eventFilter(watched, event);
        auto* const key = static_cast<QKeyEvent*>(event);
        if ((key->key() != Qt::Key_Down && key->key() != Qt::Key_Up) || key->modifiers() != Qt::NoModifier)
            return QObject::eventFilter(watched, event);
        int const count = m_results->topLevelItemCount();
        if (count != 0) {
            int const current = m_results->indexOfTopLevelItem(m_results->currentItem());
            int const next = key->key() == Qt::Key_Down ? current + 1 : (current < 0 ? count - 1 : current - 1);
            auto* const item = m_results->topLevelItem(std::clamp(next, 0, count - 1));
            m_results->setCurrentItem(item);
            m_results->scrollToItem(item);
        }
        return true;
    }

    QTreeWidget* m_results;
};

qsizetype chooseMatch(QWidget* parent, QList<Match> const& all)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("FindToolsAndViews"));
    dialog.setWindowTitle(MainWindow::tr("Find Tools and Views"));
    dialog.setWindowModality(Qt::WindowModal);
    auto* const column = new QVBoxLayout(&dialog);
    auto* const filter = new QLineEdit(&dialog);
    filter->setObjectName(QStringLiteral("FindToolsAndViewsText"));
    filter->setAccessibleName(MainWindow::tr("Find tools and views"));
    filter->setPlaceholderText(MainWindow::tr("Search by name"));
    filter->setClearButtonEnabled(true);
    column->addWidget(filter);
    auto* const results = new QTreeWidget(&dialog);
    results->setObjectName(QStringLiteral("FindToolsAndViewsResults"));
    results->setAccessibleName(MainWindow::tr("Matching tools and views"));
    results->setItemDelegateForColumn(0, new ElidedResultNameHelp(results));
    results->setHeaderLabels({MainWindow::tr("Name"), MainWindow::tr("Type"), MainWindow::tr("Shortcut")});
    results->header()->setStretchLastSection(false); // Leave spare space for result names.
    results->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    results->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    results->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    results->setRootIsDecorated(false);
    results->setItemsExpandable(false);
    results->setUniformRowHeights(true);
    results->setAllColumnsShowFocus(true);
    column->addWidget(results, 1);
    auto* const empty = new QLabel(MainWindow::tr("No tools or views match. Try a shorter search."), &dialog);
    empty->setObjectName(QStringLiteral("FindToolsAndViewsEmpty"));
    empty->setWordWrap(true);
    column->addWidget(empty);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    QPushButton* const choose = buttons->addButton(MainWindow::tr("Choose"), QDialogButtonBox::AcceptRole);
    choose->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    column->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(results, &QTreeWidget::currentItemChanged, &dialog, [choose](QTreeWidgetItem* current) { choose->setEnabled(current != nullptr); });
    new ResultKeys(filter, results);

    auto refilter = [&] {
        QString const query = filter->text().simplified();
        QStringList const words = query.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        QList<qsizetype> order;
        for (qsizetype i = 0; i < all.size(); ++i) {
            QString const nameAndType = all[i].name + QLatin1Char(' ') + all[i].type;
            if (std::all_of(words.cbegin(), words.cend(), [&](QString const& word) { return nameAndType.contains(word, Qt::CaseInsensitive); }))
                order.append(i);
        }
        auto rank = [&](qsizetype i) {
            return all[i].name.compare(query, Qt::CaseInsensitive) == 0 ? 0 : all[i].name.startsWith(query, Qt::CaseInsensitive) ? 1 : 2;
        };
        std::stable_sort(order.begin(), order.end(), [&](qsizetype a, qsizetype b) { return rank(a) < rank(b); });
        results->clear();
        for (qsizetype const i : std::as_const(order)) {
            Match const& hit = all[i];
            auto* const item = new QTreeWidgetItem(results, {hit.name, hit.type, hit.shortcut.toString(QKeySequence::NativeText)});
            item->setIcon(0, hit.icon);
            item->setToolTip(0, QStringLiteral("<qt><span style=\"white-space: pre-wrap;\">%1</span><br>%2</qt>")
                                  .arg(hit.name.toHtmlEscaped(), hit.type.toHtmlEscaped()));
            item->setData(0, Qt::UserRole, i);
        }
        empty->setVisible(order.isEmpty());
        results->setCurrentItem(query.isEmpty() || order.isEmpty() ? nullptr : results->topLevelItem(0));
        choose->setEnabled(results->currentItem() != nullptr);
    };
    QObject::connect(filter, &QLineEdit::textChanged, &dialog, [&] {
        QToolTip::hideText(); // The hovered row can disappear without the pointer leaving.
        refilter();
    });
    qsizetype picked = -1;
    auto accept = [&] {
        if (QTreeWidgetItem* const item = results->currentItem()) {
            picked = item->data(0, Qt::UserRole).toLongLong();
            dialog.accept();
        }
    };
    QObject::connect(filter, &QLineEdit::returnPressed, &dialog, accept);
    QObject::connect(choose, &QPushButton::clicked, &dialog, accept);
    QObject::connect(results, &QTreeWidget::itemActivated, &dialog, accept);

    refilter();
    dialog.resize(490, 420);
    filter->setFocus(Qt::OtherFocusReason);
    QTimer::singleShot(0, &dialog, [&dialog, filter] {
        dialog.activateWindow();
        filter->setFocus(Qt::OtherFocusReason);
    });
    return dialog.exec() == QDialog::Accepted ? picked : -1;
}

}  // namespace

void MainWindow::onActionFindToolsAndViews()
{
    // Let the triggering key or click finish before the modal view takes focus.
    QTimer::singleShot(0, this, [this] {
        if (QApplication::activeModalWidget())
            return;
        QList<Match> all;
        QString const toolType = tr("Tool");
        auto addTool = [&](QAction* action) {
            if (!action || !action->isEnabled() || !action->isVisible())
                return;
            all.append(Match{withoutMnemonic(action->text()), toolType, action->icon(), action->shortcut(), [this, action] {
                if (!action->isEnabled())
                    return;
                action->trigger();
                QTimer::singleShot(0, m_canvas, [canvas = m_canvas] {
                    if (canvas->isVisible() && !canvas->visibleRegion().isEmpty()) {
                        canvas->window()->activateWindow();
                        canvas->setFocus(Qt::OtherFocusReason);
                    }
                });
            }});
        };
        if (QAction* const brush = m_actions->action(QStringLiteral("ToolBrush")); brush && brush->actionGroup())
            for (QAction* const tool : brush->actionGroup()->actions())
                addTool(tool);
        for (char const* id : {"ToolTranslate", "ToolRotate", "ToolScale", "ToolSkew", "ToolMaintainSize"})
            addTool(m_actions->action(QLatin1String(id)));

        QString const viewType = tr("View");
        auto addView = [&](QString const& name, std::function<void()> choose, QString const& originalName = {}) {
            // The filter matches both columns. Keep the custom label while
            // making its original panel distinguishable and searchable.
            QString const type = originalName.isEmpty() || originalName == name
                ? viewType : tr("View (%1)").arg(originalName);
            all.append(Match{name, type, {}, {}, std::move(choose)});
        };
        addView(tr("Camera"), [this] {
            setCameraShown(true);
            m_canvas->setDrawingView(false);
            m_canvas->setFocus(Qt::OtherFocusReason);
        });
        addView(tr("Drawing"), [this] {
            setDrawingWindowShown(true);
            if (Canvas* const drawing = drawingWindowView()) {
                drawing->window()->activateWindow();
                drawing->setFocus(Qt::OtherFocusReason);
            }
        });
        for (QDockWidget* const dock : std::as_const(m_docks))
            addView(dock->windowTitle(), [this, dock] {
                restorePanelFold(dock);
                if (dockWidgetArea(dock) == Qt::NoDockWidgetArea && !dock->isFloating())
                    showView(dock);
                else
                    dock->show();
                dock->raise();
                if (dock->isFloating())
                    dock->activateWindow();
                setActiveView(dock->findChild<QWidget*>(QStringLiteral("ViewFrame")));
                if (QWidget* const content = dock->widget()) {
                    QWidget* focus = content;
                    if (auto* const objects = content->findChild<ObjectsPanel*>()) {
                        QTreeWidget* const list = objects->list();
                        if (list->isVisible() && list->isEnabled() && list->focusPolicy() != Qt::NoFocus
                            && !list->viewport()->visibleRegion().isEmpty())
                            focus = list;
                    } else if (dock->objectName() == QLatin1String("TimelineDock") && m_timeline
                               && content->isAncestorOf(m_timeline) && m_timeline->isVisible() && m_timeline->isEnabled()
                               && m_timeline->focusPolicy() != Qt::NoFocus && !m_timeline->viewport()->visibleRegion().isEmpty()) {
                        focus = m_timeline;
                    } else if (dock->objectName() == QLatin1String("NodeLibraryDock")) {
                        if (auto* const search = content->findChild<QLineEdit*>(QStringLiteral("NodeLibrarySearch"));
                            search && search->isVisible() && search->isEnabled() && search->focusPolicy() != Qt::NoFocus
                            && !search->visibleRegion().isEmpty())
                            focus = search;
                    }
                    focus->setFocus(Qt::OtherFocusReason);
                }
            }, dock->property("defaultPanelTitle").toString());

        std::stable_sort(all.begin(), all.end(), [](Match const& a, Match const& b) { return a.name.localeAwareCompare(b.name) < 0; });
        QPointer<QWidget> const previousFocus = QApplication::focusWidget();
        qsizetype const picked = chooseMatch(this, all);
        if (picked >= 0 && picked < all.size()) {
            all[picked].choose();
        } else if (previousFocus) {
            QTimer::singleShot(0, previousFocus, [previousFocus] {
                if (previousFocus && previousFocus->isVisible()) {
                    previousFocus->window()->activateWindow();
                    previousFocus->setFocus(Qt::OtherFocusReason);
                }
            });
        }
    });
}
