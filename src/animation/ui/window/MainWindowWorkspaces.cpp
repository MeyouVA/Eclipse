// Eclipse - the main window: workspaces - the arrangements of the views.
#include "animation/ui/window/MainWindow.h"
#include "model/geometry/Deform.h"

#include <QApplication>
#include <QDataStream>
#include <QJsonArray>
#include <QDockWidget>
#include <QIODevice>
#include <QResizeEvent>
#include <QShowEvent>

#include <algorithm>
#include <array>
#include <utility>
#include <QInputDialog>
#include <QMenu>
#include <QSettings>
#include <QToolBar>
#include <QJsonDocument>

#include "actions/manager/ActionManager.h"
#include "actions/dialogs/ShortcutsDialog.h"
#include "model/document/Commands.h"
#include "canvas/Canvas.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/timeline/Timeline.h"
#include "actions/widgets/ElidedLabel.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "animation/ui/window/WelcomeDialog.h"
#include "animation/ui/timeline/FunctionView.h"
#include "animation/ui/panels/LibraryView.h"
#include "animation/ui/views/DepthView.h"

#include "animation/ui/window/MainWindowPrivate.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

QStringList MainWindow::builtinWorkspaces()
{
    return {QStringLiteral("Default"), QStringLiteral("Hand-Drawn"), QStringLiteral("Animating"), QStringLiteral("Compositing")};
}

QStringList MainWindow::workspaces() const
{
    QStringList names = builtinWorkspaces();
    QSettings s = settings();
    s.beginGroup(QStringLiteral("workspaces"));
    for (QString const& name : s.childKeys())
        if (!names.contains(name))
            names << name;
    s.endGroup();
    // In the order the Workspace Manager put them in (those it has not seen yet after them).
    QStringList const order = s.value(QStringLiteral("workspaceOrder")).toStringList();
    QStringList sorted;
    for (QString const& name : order)
        if (names.contains(name) && !sorted.contains(name))
            sorted << name;
    for (QString const& name : std::as_const(names))
        if (!sorted.contains(name))
            sorted << name;
    return sorted;
}

bool MainWindow::workspaceInToolbar(QString const& name) const
{
    return !settings().value(QStringLiteral("workspaceHidden")).toStringList().contains(name);
}

void MainWindow::setWorkspaceInToolbar(QString const& name, bool shown)
{
    QStringList hidden = settings().value(QStringLiteral("workspaceHidden")).toStringList();
    hidden.removeAll(name);
    if (!shown)
        hidden << name;
    settings().setValue(QStringLiteral("workspaceHidden"), hidden);
    refreshWorkspaceBox();
}


#ifdef Q_OS_WIN
static constexpr auto workspaceRenameCase = Qt::CaseInsensitive;
#else
static constexpr auto workspaceRenameCase = Qt::CaseSensitive;
#endif

static QString workspaceRenameProblem(QString const& name, QString const& target, QStringList const& names, QSettings const& store)
{
    if (target.isEmpty() || target.contains(QLatin1Char('/')))
        return MainWindow::tr("Choose a workspace name without slashes.");
    if (name != target && name.compare(target, workspaceRenameCase) == 0)
        return MainWindow::tr("To change only capitalization, rename to a different name first.");
    if (names.contains(target, workspaceRenameCase))
        return MainWindow::tr("Workspace already exists.");
    auto const keys = store.allKeys();
    for (QString const& group : {QStringLiteral("workspaces/"), QStringLiteral("workspaceExtras/"), QStringLiteral("workspaceBase/")}) {
        QString const key = group + target;
        QString const prefix = key + QLatin1Char('/');
        if (store.contains(key) || std::any_of(keys.cbegin(), keys.cend(), [&prefix](QString const& existing) {
                return existing.startsWith(prefix, workspaceRenameCase);
            }))
            return MainWindow::tr("Workspace already exists.");
    }
    return QString();
}

static bool workspaceSettingsMatch(QSettings const& store, QVariantMap const& values)
{
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        if (!store.contains(it.key()) || store.value(it.key()) != it.value())
            return false;
    return true;
}

bool MainWindow::renameWorkspace(QString const& name, QString const& to)
{
    QString const target = to.trimmed();
    auto const names = workspaces();
    if (builtinWorkspaces().contains(name) || !names.contains(name))
        return false;
    QSettings store = settings();
    store.sync();
    QString const layout = QStringLiteral("workspaces/") + name;
    if (store.status() != QSettings::NoError || !store.contains(layout) || !workspaceRenameProblem(name, target, names, store).isEmpty())
        return false;

    QVariantMap original, staged;
    auto copy = [&](QString const& from, QString const& into) {
        QVariant const value = store.value(from);
        original.insert(from, value);
        staged.insert(into, value);
    };
    copy(layout, QStringLiteral("workspaces/") + target);
    QString const extras = QStringLiteral("workspaceExtras/") + name + QLatin1Char('/');
    QString const newExtras = QStringLiteral("workspaceExtras/") + target + QLatin1Char('/');
    for (QString const& key : store.allKeys())
        if (key.startsWith(extras, workspaceRenameCase))
            copy(key, newExtras + key.mid(extras.size()));
    if (QString const base = QStringLiteral("workspaceBase/") + name; store.contains(base))
        copy(base, QStringLiteral("workspaceBase/") + target);

    QString const orderKey = QStringLiteral("workspaceOrder"), hiddenKey = QStringLiteral("workspaceHidden");
    QStringList order = store.value(orderKey).toStringList();
    if (order.contains(name)) {
        for (QString& entry : order)
            if (entry == name)
                entry = target;
        staged.insert(orderKey, order);
    }
    QStringList hidden = store.value(hiddenKey).toStringList();
    if (hidden.removeAll(name) > 0)
        staged.insert(hiddenKey, hidden << target);

    QVariantMap previous;
    QStringList retired;
    bool complete = false;
    auto const rollback = qScopeGuard([&] {
        if (complete)
            return;
        QSettings recovery = settings();
        for (QString const& key : std::as_const(retired))
            if (!recovery.contains(key))
                recovery.setValue(key, original.value(key));
        recovery.sync();
        // Retain any complete new copy if the original cannot be recovered.
        if (!workspaceSettingsMatch(recovery, original))
            return;
        for (auto it = previous.cbegin(); it != previous.cend(); ++it)
            if (recovery.contains(it.key()) && recovery.value(it.key()) == staged.value(it.key())) {
                if (it.value().isValid())
                    recovery.setValue(it.key(), it.value());
                else
                    recovery.remove(it.key());
            }
        recovery.sync();
    });

    for (auto it = staged.cbegin(); it != staged.cend(); ++it) {
        if (it.key() != orderKey && it.key() != hiddenKey && store.contains(it.key()))
            return false;
        previous.insert(it.key(), store.value(it.key()));
        store.setValue(it.key(), it.value());
        if (store.status() != QSettings::NoError)
            return false;
    }
    store.sync();
    if (store.status() != QSettings::NoError || !workspaceSettingsMatch(store, staged) || !workspaceSettingsMatch(store, original))
        return false;

    QStringList oldKeys = original.keys();
    oldKeys.removeAll(layout);
    oldKeys << layout;
    for (QString const& key : std::as_const(oldKeys)) {
        if (!store.contains(key) || store.value(key) != original.value(key))
            return false;
        store.remove(key);
        bool const erased = !store.contains(key);
        if (erased)
            retired << key;
        if (!erased || store.status() != QSettings::NoError)
            return false;
    }
    store.sync();
    if (store.status() != QSettings::NoError)
        return false;

    complete = true;
    if (m_workspace == name)
        m_workspace = target;
    refreshWorkspaceBox();
    return true;
}

QString MainWindow::duplicateWorkspace(QString const& name)
{
    QStringList const names = workspaces();
    if (!names.contains(name))
        return QString();
    QSettings s = settings();
    QString const layouts = QStringLiteral("workspaces/");
    QString const bases = QStringLiteral("workspaceBase/");
    QString copy = tr("%1 Copy").arg(name);
    // Native settings can treat a case-only variant as the same existing key.
    for (int k = 2; names.contains(copy) || s.contains(layouts + copy); ++k)
        copy = tr("%1 Copy %2").arg(name).arg(k);
    if (name == m_workspace) {
        if (!restoreWorkspacePreview())
            return QString();
        // Copy the live arrangement without storing transient folds as closed panes.
        QByteArray const layout = expandedWorkspaceSnapshot(true);
        if (layout.isEmpty()) {
            statusBar()->showMessage(tr("Could not duplicate the workspace layout."), 5500);
            return QString();
        }
        s.setValue(layouts + copy, layout);
        saveWorkspaceExtras(copy);
    } else if (s.contains(layouts + name)) {
        s.setValue(layouts + copy, s.value(layouts + name));
        if (s.contains(bases + name))
            s.setValue(bases + copy, s.value(bases + name));
        for (QString const& key : s.allKeys())
            if (key.startsWith(QStringLiteral("workspaceExtras/") + name + QLatin1Char('/')))
                s.setValue(QStringLiteral("workspaceExtras/") + copy + key.mid(QStringLiteral("workspaceExtras/").size() + name.size()), s.value(key));
    } else {
        // A built-in one never changed: made as that one is, when it is first opened.
        s.setValue(layouts + copy, QByteArray());
        s.setValue(bases + copy, s.value(bases + name, name));
    }
    QStringList order = workspaces();
    order.removeAll(copy);
    order.insert(order.indexOf(name) + 1, copy);
    s.setValue(QStringLiteral("workspaceOrder"), order);
    refreshWorkspaceBox();
    return copy;
}

bool MainWindow::deleteWorkspace(QString const& name)
{
    if (builtinWorkspaces().contains(name) || !workspaces().contains(name))
        return false;
    QSettings s = settings();
    s.remove(QStringLiteral("workspaces/") + name);
    s.remove(QStringLiteral("workspaceExtras/") + name);
    s.remove(QStringLiteral("workspaceBase/") + name);
    if (m_workspace == name) {
        m_workspace = QStringLiteral("Default");
        loadWorkspace(m_workspace);
    }
    refreshWorkspaceBox();
    return true;
}

bool MainWindow::moveWorkspace(QString const& name, int by)
{
    QStringList order = workspaces();
    int const at = int(order.indexOf(name)), to = at + by;
    if (at < 0 || to < 0 || to >= order.size())
        return false;
    order.move(at, to);
    settings().setValue(QStringLiteral("workspaceOrder"), order);
    refreshWorkspaceBox();
    return true;
}

bool MainWindow::workspaceChanged() const
{
    if (m_cleanWorkspace.isEmpty())
        return false;
    QByteArray const layout = m_workspacePreview
        ? QByteArray::fromBase64(m_workspacePreview->state["layout"].toString().toLatin1())
        : saveState(kLayoutVersion);
    return layout != m_cleanWorkspace;
}

void MainWindow::markWorkspaceClean()
{
    if (!m_workspacePreview)
        m_cleanWorkspace = saveState(kLayoutVersion);
}

void MainWindow::onActionSaveWorkspace()
{
    if (m_workspacePreview || !m_persistWorkspaces)
        return;
    QByteArray const layout = expandedWorkspaceSnapshot();
    if (layout.isEmpty()) {
        statusBar()->showMessage(tr("Could not save the workspace layout."), 5500);
        return;
    }
    settings().setValue(QStringLiteral("workspaces/") + m_workspace, layout);
    saveWorkspaceExtras(m_workspace, false);
    markWorkspaceClean();
    m_explicitWorkspaceSnapshot.reset();
    if (!m_folds.isEmpty() || std::any_of(m_splitLengthsBeforeFold.cbegin(), m_splitLengthsBeforeFold.cend(),
                                         [](QList<int> const& lengths) { return !lengths.isEmpty(); }))
        m_explicitWorkspaceSnapshot = std::make_unique<ExplicitWorkspaceSnapshot>(
            ExplicitWorkspaceSnapshot{m_workspace, layout, liveWorkspaceFingerprint()});
    statusBar()->showMessage(tr("Workspace %1 saved.").arg(m_workspace), 4000);
}

void MainWindow::onActionWorkspaceManager()
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("WorkspaceManager"));
    dialog.setWindowTitle(tr("Workspace Manager"));
    QListWidget* const list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("WorkspaceList"));
    auto fill = [&, this](QString const& pick) {
        QSignalBlocker const block(list);
        list->clear();
        for (QString const& name : workspaces()) {
            QListWidgetItem* const item = new QListWidgetItem(builtinWorkspaces().contains(name) ? tr("%1  (built in)").arg(name) : name, list);
            item->setData(Qt::UserRole, name);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(workspaceInToolbar(name) ? Qt::Checked : Qt::Unchecked);
            item->setToolTip(tr("Ticked: in the workspace list of the toolbar."));
            if (name == pick)
                list->setCurrentItem(item);
        }
    };
    auto current = [list] { return list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : QString(); };
    fill(m_workspace);
    connect(list, &QListWidget::itemChanged, &dialog, [this](QListWidgetItem* item) {
        setWorkspaceInToolbar(item->data(Qt::UserRole).toString(), item->checkState() == Qt::Checked);
    });
    QPushButton* const rename = new QPushButton(tr("Rename..."), &dialog);
    rename->setObjectName(QStringLiteral("WorkspaceRename"));
    rename->setToolTip(tr("Rename the selected workspace"));
    QPushButton* const duplicate = new QPushButton(tr("Duplicate"), &dialog);
    duplicate->setObjectName(QStringLiteral("WorkspaceDuplicate"));
    QPushButton* const remove = new QPushButton(tr("Delete"), &dialog);
    remove->setObjectName(QStringLiteral("WorkspaceDelete"));
    remove->setToolTip(tr("Delete the selected workspace"));
    QPushButton* const up = new QPushButton(tr("Move Up"), &dialog);
    up->setObjectName(QStringLiteral("WorkspaceUp"));
    up->setToolTip(tr("Move the workspace up"));
    QPushButton* const down = new QPushButton(tr("Move Down"), &dialog);
    down->setObjectName(QStringLiteral("WorkspaceDown"));
    down->setToolTip(tr("Move the workspace down"));
    QPushButton* const use = new QPushButton(tr("Use"), &dialog);
    use->setObjectName(QStringLiteral("WorkspaceUse"));
    use->setToolTip(tr("Switch to the selected workspace"));
    auto* const workspaceStatus = new ElidedLabel(&dialog);
    workspaceStatus->setObjectName(QStringLiteral("WorkspaceCurrentLayout"));
    workspaceStatus->setTextFormat(Qt::PlainText);
    workspaceStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    workspaceStatus->setWidthMode(ElidedLabel::WidthMode::Readout);
    auto enable = [&, this] {
        QString const summary = m_workspacePreview ? tr("Preset preview: %1").arg(m_workspace) : tr("In use: %1").arg(m_workspace);
        if (workspaceStatus->fullText() != summary)
            workspaceStatus->setFullText(summary, QStringLiteral("<qt>%1</qt>").arg(summary.toHtmlEscaped()));
        QString const name = current();
        bool const builtin = builtinWorkspaces().contains(name);
        rename->setEnabled(!name.isEmpty() && !builtin);
        remove->setEnabled(!name.isEmpty() && !builtin);
        duplicate->setEnabled(!name.isEmpty());
        if (name == m_workspace)
            duplicate->setToolTip(m_workspacePreview ? tr("Copy your layout, not the preset preview")
                                                     : tr("Copy the current layout without switching workspaces"));
        else
            duplicate->setToolTip(tr("Copy the selected saved layout or preset"));
        up->setEnabled(list->currentRow() > 0);
        down->setEnabled(list->currentRow() >= 0 && list->currentRow() + 1 < list->count());
        use->setEnabled(!name.isEmpty() && name != m_workspace);
    };
    connect(list, &QListWidget::currentRowChanged, &dialog, enable);
    connect(rename, &QPushButton::clicked, &dialog, [&, this] {
        QString const name = current();
        bool ok = false;
        QString const to = QInputDialog::getText(&dialog, tr("Rename Workspace"), tr("Enter the new workspace name:"), QLineEdit::Normal, name, &ok).trimmed();
        if (!ok || to == name)
            return;
        QString const problem = workspaceRenameProblem(name, to, workspaces(), settings());
        if (!problem.isEmpty() || !renameWorkspace(name, to)) {
            QMessageBox::information(&dialog, tr("Rename Workspace"),
                                     problem.isEmpty() ? tr("Could not complete the workspace rename.") : problem);
            return;
        }
        fill(to);
        enable();
    });
    connect(duplicate, &QPushButton::clicked, &dialog, [&, this] {
        if (QString const copy = duplicateWorkspace(current()); !copy.isEmpty())
            fill(copy);
        enable();
    });
    connect(remove, &QPushButton::clicked, &dialog, [&, this] {
        QString const name = current();
        if (QMessageBox::question(&dialog, tr("Delete Workspace"), tr("Delete the workspace %1?").arg(name)) != QMessageBox::Yes)
            return;
        deleteWorkspace(name);
        fill(m_workspace);
        enable();
    });
    connect(up, &QPushButton::clicked, &dialog, [&, this] {
        QString const name = current();
        moveWorkspace(name, -1);
        fill(name);
        enable();
    });
    connect(down, &QPushButton::clicked, &dialog, [&, this] {
        QString const name = current();
        moveWorkspace(name, 1);
        fill(name);
        enable();
    });
    connect(use, &QPushButton::clicked, &dialog, [&, this] {
        switchWorkspace(current());
        enable();
    });
    connect(list, &QListWidget::itemDoubleClicked, use, &QPushButton::click);
    QVBoxLayout* const buttons = new QVBoxLayout;
    for (QPushButton* b : {use, rename, duplicate, remove, up, down})
        buttons->addWidget(b);
    buttons->addStretch(1);
    QHBoxLayout* const middle = new QHBoxLayout;
    middle->addWidget(list, 1);
    middle->addLayout(buttons);
    QDialogButtonBox* const close = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(close, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QVBoxLayout* const layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Your Workspaces (ticked: in the toolbar's list):"), &dialog));
    layout->addLayout(middle, 1);
    QHBoxLayout* const footer = new QHBoxLayout;
    footer->addWidget(workspaceStatus, 1);
    footer->addWidget(close);
    layout->addLayout(footer);
    enable();
    use->setDefault(true);
    dialog.resize(420, 320);
    dialog.exec();
}

// The toolbars for one kind of work stay away until that work is done (Windows > Toolbars has them all).
// Two toolbars are for one kind of work each; the others are always wanted.
static bool usualToolbar(QString const& id, QString const& workspace)
{
    return id == QLatin1String("AdvancedAnimationToolbar") ? workspace == QLatin1String("Animating")
           : id == QLatin1String("EasyFlippingToolbar") ? workspace == QLatin1String("Hand-Drawn") : true;
}

void MainWindow::showUsualToolbars(QString const& workspace)
{
    for (QToolBar* bar : std::as_const(m_toolbars))
        bar->setVisible(usualToolbar(bar->objectName(), workspace));
}

void MainWindow::applyBuiltinWorkspace(QString const& name)
{
    QDockWidget* const timeline = dockOf("TimelineDock");
    QDockWidget* const tool = dockOf("ToolPropertiesDock");
    QDockWidget* const layerProps = dockOf("LayerPropertiesDock");
    QDockWidget* const colour = dockOf("ColourDock");
    QDockWidget* const xsheet = dockOf("XsheetDock");
    QDockWidget* const objects = dockOf("ObjectsDock");
    // Start from nothing: a dock keeps its old place otherwise.
    for (QDockWidget* d : std::as_const(m_docks)) {
        d->hide();
        d->setFloating(false);
        removeDockWidget(d);
    }
    auto place = [this](QDockWidget* d, Qt::DockWidgetArea area) {
        addDockWidget(area, d);
        d->show();
    };
    auto tab = [this](QDockWidget* first, QDockWidget* second) {
        tabifyDockWidget(first, second);
        second->show();
    };
    showUsualToolbars(name);

    if (name == QLatin1String("Hand-Drawn")) {
        place(tool, Qt::LeftDockWidgetArea);
        place(colour, Qt::LeftDockWidgetArea);
        place(xsheet, Qt::RightDockWidgetArea);
        place(timeline, Qt::BottomDockWidgetArea);
        tab(tool, layerProps);
        tool->raise();
        resizeDocks({xsheet, tool}, {330, 340}, Qt::Horizontal);
        resizeDocks({timeline}, {150}, Qt::Vertical);
    } else if (name == QLatin1String("Compositing")) {
        QDockWidget* const nodeView = dockOf("NodeViewDock");
        QDockWidget* const nodeLibrary = dockOf("NodeLibraryDock");
        place(nodeView, Qt::RightDockWidgetArea);
        place(layerProps, Qt::RightDockWidgetArea);
        place(timeline, Qt::BottomDockWidgetArea);
        tab(layerProps, nodeLibrary);
        tab(layerProps, tool);
        tab(timeline, xsheet);
        nodeView->raise();
        layerProps->raise();
        timeline->raise();
        QSize const size = isVisible() && !isMinimized() ? this->size() : screen()->availableGeometry().size();
        resizeDocks({nodeView}, {std::max(420, size.width() * 620 / 1920)}, Qt::Horizontal);
        resizeDocks({nodeView, layerProps}, {460, 300}, Qt::Vertical);
        resizeDocks({timeline}, {std::max(170, size.height() * 200 / 1080)}, Qt::Vertical);
    } else if (name == QLatin1String("Animating")) {
        // Moving layers: a tall timeline, the numbers of the layer at hand.
        place(layerProps, Qt::RightDockWidgetArea);
        place(colour, Qt::RightDockWidgetArea);
        place(timeline, Qt::BottomDockWidgetArea);
        tab(colour, tool);
        tab(timeline, xsheet);
        colour->raise();
        timeline->raise();
        // (Wide enough for both numbers of a pair, where the window has the room.)
        QSize const size = isVisible() && !isMinimized() ? this->size() : screen()->availableGeometry().size();
        resizeDocks({layerProps}, {std::max(270, size.width() * 430 / 1920)}, Qt::Horizontal);
        resizeDocks({timeline}, {300}, Qt::Vertical);
    } else {
        place(objects, Qt::RightDockWidgetArea);
        place(colour, Qt::RightDockWidgetArea);
        place(timeline, Qt::BottomDockWidgetArea);
        tab(objects, tool);
        tab(objects, dockOf("LibraryDock"));
        tab(timeline, dockOf("NodeLibraryDock"));
        colour->raise();
        timeline->raise();
        QSize const size = isVisible() && !isMinimized() ? this->size() : screen()->availableGeometry().size();
        resizeDocks({objects}, {std::max(360, size.width() * 520 / 1920)}, Qt::Horizontal);
        resizeDocks({objects, colour}, {359, 376}, Qt::Vertical);
        resizeDocks({timeline}, {std::max(190, size.height() * 243 / 1080)}, Qt::Vertical);
    }
    // The drawings of the layer sit behind its properties, where those are shown.
    QDockWidget* const substitution = dockOf("DrawingSubstitutionDock");
    if (name == QLatin1String("Hand-Drawn") || name == QLatin1String("Animating")) {
        tabifyDockWidget(layerProps, substitution);
        substitution->show();
    }
    if (name != QLatin1String("Default"))
        (name == QLatin1String("Animating") ? layerProps : tool)->raise();
    // And the graph of the scene behind the colours (where it is not out on its own).
    if (name != QLatin1String("Compositing")) {
        QDockWidget* const nodes = dockOf("NodeViewDock");
        tabifyDockWidget(colour, nodes);
        nodes->show();
        colour->raise();
    } else {
        place(colour, Qt::LeftDockWidgetArea);
        colour->hide();
    }
    if (name == QLatin1String("Default")) {
        layout()->activate();
        tool->raise();
        objects->raise();
    }
}

bool MainWindow::restoreSavedDockLayout(QByteArray const& state)
{
    if (state.isEmpty())
        return false;
    // Qt otherwise keeps Objects in a restored layout that did not contain it.
    QByteArray const before = saveState(kLayoutVersion);
    QDockWidget* const objects = dockOf("ObjectsDock");
    objects->hide();
    objects->setFloating(false);
    removeDockWidget(objects);
    if (restoreState(state, kLayoutVersion))
        return true;
    restoreState(before, kLayoutVersion);
    return false;
}

void MainWindow::loadWorkspace(QString const& name, bool deferClean)
{
    m_explicitWorkspaceSnapshot.reset();
    QByteArray const saved = m_persistWorkspaces ? settings().value(QStringLiteral("workspaces/") + name).toByteArray() : QByteArray();
    QString const base = settings().value(QStringLiteral("workspaceBase/") + name, name).toString();
    if (restoreSavedDockLayout(saved)) {
        // One kept before the Animate toolbar was made shows every toolbar: the two for one kind of work only are put away.
        QByteArray animate;
        QDataStream name16(&animate, QIODevice::WriteOnly);
        name16 << QStringLiteral("AnimateToolbar");
        if (!saved.contains(animate))
            for (QToolBar* bar : std::as_const(m_toolbars))
                if (!usualToolbar(bar->objectName(), base))
                    bar->hide();
    } else {
        // A copy of a built-in one that has not been changed yet is made as that one is.
        applyBuiltinWorkspace(builtinWorkspaces().contains(base) ? base : QStringLiteral("Default"));
    }
    if (m_persistWorkspaces)
        loadWorkspaceExtras(name);
    // (What it is now is what it was opened as: changes are told from that, once the window has settled.)
    if (isVisible() && deferClean)
        QTimer::singleShot(0, this, [this] { markWorkspaceClean(); });
}

static void writeWorkspaceExtras(QSettings& store, QString const& name, QWidget const* cameraWindow,
                                 Qt::DockWidgetArea cameraDock, QWidget const* drawing)
{
    QString const at = QStringLiteral("workspaceExtras/") + name + QLatin1Char('/');
    store.setValue(at + QStringLiteral("cameraFloating"), cameraWindow != nullptr);
    store.setValue(at + QStringLiteral("cameraDock"), int(cameraDock));
    if (cameraWindow)
        store.setValue(at + QStringLiteral("cameraGeometry"), cameraWindow->saveGeometry());
    store.setValue(at + QStringLiteral("drawingWindow"), drawing && drawing->isVisible());
    if (drawing)
        store.setValue(at + QStringLiteral("drawingGeometry"), drawing->saveGeometry());
}

void MainWindow::saveWorkspaceExtras(QString const& name, bool withCameraPlacement)
{
    QSettings store = settings();
    writeWorkspaceExtras(store, name, withCameraPlacement ? m_cameraWindow : nullptr,
                         withCameraPlacement ? cameraDockArea() : Qt::NoDockWidgetArea,
                         findChild<QWidget*>(QStringLiteral("DrawingWindow"), Qt::FindDirectChildrenOnly));
}

void MainWindow::loadWorkspaceExtras(QString const& name)
{
    QSettings const s = settings();
    QString const at = QStringLiteral("workspaceExtras/") + name + QLatin1Char('/');
    bool const floating = s.value(at + QStringLiteral("cameraFloating"), false).toBool();
    int const docked = floating ? 0 : s.value(at + QStringLiteral("cameraDock"), 0).toInt();
    setCameraDocked(docked == Qt::LeftDockWidgetArea || docked == Qt::RightDockWidgetArea || docked == Qt::BottomDockWidgetArea || docked == Qt::TopDockWidgetArea
                        ? Qt::DockWidgetArea(docked) : Qt::NoDockWidgetArea);
    setCameraFloating(floating);
    if (floating && m_cameraWindow && s.contains(at + QStringLiteral("cameraGeometry")))
        m_cameraWindow->restoreGeometry(s.value(at + QStringLiteral("cameraGeometry")).toByteArray());
    bool const drawing = s.value(at + QStringLiteral("drawingWindow"), false).toBool();
    setDrawingWindowShown(drawing);
    if (QWidget* const window = findChild<QWidget*>(QStringLiteral("DrawingWindow"), Qt::FindDirectChildrenOnly); drawing && window
        && s.contains(at + QStringLiteral("drawingGeometry")))
        window->restoreGeometry(s.value(at + QStringLiteral("drawingGeometry")).toByteArray());
}

QByteArray MainWindow::expandedWorkspaceSnapshot(bool keepCameraPlacement)
{
    QByteArray const live = saveState(kLayoutVersion);
    bool const expandMiddle = !keepCameraPlacement && m_middleCollapsed;
    bool needExpansion = expandMiddle || (!keepCameraPlacement && m_cameraDock) || !m_folds.isEmpty();
    for (auto const& side : m_collapsed)
        needExpansion = needExpansion || !side.isEmpty();
    if (!needExpansion)
        return live;

    // Open transient folds for the saved layout without moving the live Camera or its editor.
    bool const middleCollapsed = m_middleCollapsed;
    auto const sizes = m_sizesBeforeMiddle;
    auto const sideSplits = m_splitLengthsBeforeFold;
    auto const folds = m_folds;
    std::array<QList<QDockWidget*>, SideCount> sides, fronts;
    for (int side = 0; side < SideCount; ++side) {
        sides[side] = m_collapsed[side];
        fronts[side] = m_collapsedFront[side];
    }
    QJsonObject const navigation = projectUiState();
    QPointer<QWidget> const focus = QApplication::focusWidget();
    QList<QDockWidget*> unplaced, quiet;
    for (QDockWidget* const dock : std::as_const(m_docks)) {
        if (!dock->isFloating() && dockWidgetArea(dock) == Qt::NoDockWidgetArea)
            unplaced << dock;
        if (dock->isFloating() && !dock->testAttribute(Qt::WA_ShowWithoutActivating)) {
            dock->setAttribute(Qt::WA_ShowWithoutActivating);
            quiet << dock;
        }
    }
    bool const paint = updatesEnabled();
    if (paint)
        setUpdatesEnabled(false);
    auto const reset = qScopeGuard([&] {
        for (QDockWidget* const dock : std::as_const(quiet))
            dock->setAttribute(Qt::WA_ShowWithoutActivating, false);
        if (paint)
            setUpdatesEnabled(true);
    });

    // Use the Camera's footprint in the temporarily expanded middle. Leave its
    // actual view, including fitted zoom and any draft, in its original container.
    class CameraFootprint final : public QWidget {
    public:
        explicit CameraFootprint(QWidget const& view)
            : m_hint(view.sizeHint()), m_minimumHint(view.minimumSizeHint())
        {
            setSizePolicy(view.sizePolicy());
            setMinimumSize(view.minimumSize());
            setMaximumSize(view.maximumSize());
        }
        QSize sizeHint() const override { return m_hint; }
        QSize minimumSizeHint() const override { return m_minimumHint; }
    private:
        QSize m_hint, m_minimumHint;
    };
    CameraFootprint footprint(*m_cameraPanel);
    bool const cameraHeld = expandMiddle && !m_cameraWindow && !m_cameraDock && !m_cameraPanel->isHidden();
    if (expandMiddle) {
        if (cameraHeld)
            m_cameraPanel->hide();
        centralWidget()->layout()->addWidget(&footprint);
        footprint.show();
    }
    if (!keepCameraPlacement && m_cameraDock)
        removeDockWidget(m_cameraDock);
    if (expandMiddle)
        setMiddleCollapsed(false, true);
    expandFoldedSides(true);
    QByteArray const expanded = saveState(kLayoutVersion);

    m_collapsing = true;
    m_middleCollapsed = middleCollapsed;
    centralWidget()->setVisible(!middleCollapsed);
    if (expandMiddle) {
        centralWidget()->layout()->removeWidget(&footprint);
        if (cameraHeld)
            m_cameraPanel->show();
    }
    bool const animate = isAnimated();
    setAnimated(false);
    bool const restored = restoreState(live, kLayoutVersion);
    // Qt also gives previously unplaced docks back their remembered areas.
    for (QDockWidget* const dock : std::as_const(unplaced))
        if (dockWidgetArea(dock) != Qt::NoDockWidgetArea)
            removeDockWidget(dock);
    layout()->activate();
    setAnimated(animate);
    m_sizesBeforeMiddle = sizes;
    m_splitLengthsBeforeFold = sideSplits;
    m_folds = folds;
    for (int side = 0; side < SideCount; ++side) {
        m_collapsed[side] = sides[side];
        m_collapsedFront[side] = fronts[side];
    }
    m_collapsing = false;
    restoreProjectLayoutNavigation(navigation);
    if (focus)
        QTimer::singleShot(0, this, [this, focus] {
            if (!focus || !focus->isVisible() || m_workspacePreview || QApplication::activePopupWidget() || QApplication::activeModalWidget())
                return;
            QWidget* const active = QApplication::activeWindow();
            QWidget* const target = focus->window();
            if (active != target) {
                // Qt may activate a restored floating dock after the layout is put back.
                // Do not activate Eclipse if focus has instead gone to another window.
                if (!active || !m_docks.contains(qobject_cast<QDockWidget*>(active)))
                    return;
                target->activateWindow();
            }
            // Queue the original window after any pending activation of a restored dock.
            if (auto* const handle = target->windowHandle())
                handle->requestActivate();
            focus->setFocus(Qt::OtherFocusReason);
        });
    return restored ? expanded : QByteArray();
}

QByteArray MainWindow::liveWorkspaceFingerprint() const
{
    auto dockNames = [](QList<QDockWidget*> const& docks) {
        QStringList names;
        for (QDockWidget const* dock : docks)
            names << dock->objectName();
        return names;
    };
    // The layout excludes keyboard focus, editor drafts and view navigation.
    QByteArray fingerprint;
    QDataStream stream(&fingerprint, QIODevice::WriteOnly);
    stream << saveState(kLayoutVersion) << saveGeometry() << m_middleCollapsed << cameraFloating() << int(cameraDockArea());
    if (m_cameraWindow)
        stream << m_cameraWindow->saveGeometry();
    QStringList visibleFronts;
    for (QDockWidget const* dock : m_docks)
        if (!dock->isHidden() && !dock->isFloating() && !dock->visibleRegion().isEmpty())
            visibleFronts << dock->objectName();
    visibleFronts.sort();
    stream << visibleFronts;
    for (int side = 0; side < SideCount; ++side)
        stream << dockNames(m_collapsed[side]) << dockNames(m_collapsedFront[side]) << m_splitLengthsBeforeFold[side];
    for (Fold const& fold : m_folds)
        stream << (fold.anchor ? fold.anchor->objectName() : QString()) << dockNames(fold.docks) << dockNames(fold.front)
             << fold.before << fold.stacked << fold.size << fold.anchorSize;
    return fingerprint;
}

void MainWindow::saveCurrentWorkspace(bool force, QByteArray const& settledLayout)
{
    if (m_workspacePreview || !m_persistWorkspaces || (!force && !m_autoSaveWorkspace))
        return;
    QSettings s = settings();
    QString const key = QStringLiteral("workspaces/") + m_workspace;
    QByteArray layout = settledLayout;
    // Don't replace an unchanged explicit save with Qt's automatic fold redistribution.
    if (auto const& saved = m_explicitWorkspaceSnapshot; saved && saved->name == m_workspace
        && saved->expanded == s.value(key).toByteArray() && saved->liveFingerprint == liveWorkspaceFingerprint())
        layout = saved->expanded;
    expandAllSides();
    s.setValue(key, layout.isEmpty() ? saveState(kLayoutVersion) : layout);
    saveWorkspaceExtras(m_workspace);
    m_explicitWorkspaceSnapshot.reset();
    markWorkspaceClean();
}

void MainWindow::switchWorkspace(QString const& name)
{
    if (!workspaces().contains(name))
        return;
    QByteArray const settled = m_workspacePreview ? m_workspacePreview->settledLayout : QByteArray();
    bool const returning = name == m_workspace;
    if (!restoreWorkspacePreview(returning) || returning)
        return;
    saveCurrentWorkspace(false, settled);
    m_workspace = name;
    loadWorkspace(name);
    refreshWorkspaceBox();
}

void MainWindow::refreshWorkspaceBox()
{
    if (!m_workspaceBox)
        return;
    QSignalBlocker const block(m_workspaceBox);
    m_workspaceBox->clear();
    // Those the Workspace Manager leaves in the toolbar's list (and the one in use, always).
    for (QString const& name : workspaces())
        if (workspaceInToolbar(name) || name == m_workspace)
            m_workspaceBox->addItem(name);
    m_workspaceBox->setCurrentText(m_workspace);
    refreshWorkspaceShelf();
}


void MainWindow::toggleWorkspacePreview()
{
    if (m_workspacePreview) {
        if (restoreWorkspacePreview(true))
            statusBar()->showMessage(tr("Your workspace layout is restored."), 4000);
        return;
    }
    if (!builtinWorkspaces().contains(m_workspace))
        return;

    auto preview = std::make_unique<WorkspacePreview>();
    preview->state = projectUiState();
    QRect const window = geometry();
    preview->state["clientRect"] = QJsonArray{window.x(), window.y(), window.width(), window.height()};
    preview->middleSizes = m_sizesBeforeMiddle;
    preview->sideSplits = m_splitLengthsBeforeFold;
    preview->focus = focusWidget();
    preview->fittedCamera = m_canvas->viewFitted();
    preview->docks = m_docks;
    for (QDockWidget* const dock : std::as_const(m_docks))
        if (!dock->isFloating() && dockWidgetArea(dock) == Qt::NoDockWidgetArea)
            preview->unplaced << dock;
    m_workspacePreview = std::move(preview);

    expandAllSides();
    // Save-on-switch or close uses this original, normally expanded arrangement, not Qt's
    // in-flight layout while the main window is being resized back from a preview.
    m_workspacePreview->settledLayout = saveState(kLayoutVersion);
    setDrawingWindowShown(false);
    applyBuiltinWorkspace(m_workspace);
    refreshWorkspaceShelf();
    statusBar()->showMessage(tr("Previewing preset defaults. Windows > Workspace > Restore My Layout returns to your layout."), 9000);
}

bool MainWindow::restoreWorkspacePreview(bool restoreFocus)
{
    if (!m_workspacePreview)
        return true;
    auto const& saved = *m_workspacePreview;
    // Restoring floated panes should not queue a new window activation over the
    // editor (or another view) that had the keyboard before the preview.
    QList<QPointer<QWidget>> quiet;
    auto showQuietly = [&](QWidget* widget) {
        if (widget && !widget->testAttribute(Qt::WA_ShowWithoutActivating)) {
            widget->setAttribute(Qt::WA_ShowWithoutActivating);
            quiet << widget;
        }
    };
    for (QDockWidget* const dock : std::as_const(m_docks))
        showQuietly(dock);
    showQuietly(findChild<QWidget*>(QStringLiteral("DrawingWindow"), Qt::FindDirectChildrenOnly));
    auto const resetActivation = qScopeGuard([&] {
        for (QPointer<QWidget> const& widget : std::as_const(quiet))
            if (widget)
                widget->setAttribute(Qt::WA_ShowWithoutActivating, false);
    });
    expandAllSides();
    if (!restoreProjectLayout(saved.state, true)) {
        statusBar()->showMessage(tr("Could not restore your workspace layout. Your saved layout was not changed."), 6500);
        return false;
    }
    auto putAsideUnusedDocks = [&] {
        // Qt may put an unused dock back on its remembered side.
        for (QDockWidget* const dock : std::as_const(m_docks))
            if (!saved.docks.contains(dock) || saved.unplaced.contains(dock)) {
                dock->hide();
                dock->setFloating(false);
                removeDockWidget(dock);
            }
    };
    putAsideUnusedDocks();
    layout()->activate();
    QByteArray const geometry = QByteArray::fromBase64(saved.state["geometry"].toString().toLatin1());
    if (geometry != saveGeometry() && restoreGeometry(geometry)) {
        // The preview's larger minimum can resize even a maximized window. Once its
        // original minimum is back, correct that client rectangle on the same screen.
        QJsonArray const rect = saved.state["clientRect"].toArray();
        QRect const original(rect.at(0).toInt(), rect.at(1).toInt(), rect.at(2).toInt(), rect.at(3).toInt());
        if (original != this->geometry() && screen()->availableGeometry().contains(original)
            && original.width() >= minimumWidth() && original.height() >= minimumHeight()) {
            Qt::WindowStates const state = windowState();
            setGeometry(original);
            if (windowState() != state)
                setWindowState(state);
        }
        layout()->activate();
        restoreSavedDockLayout(QByteArray::fromBase64(saved.state["layout"].toString().toLatin1()));
        putAsideUnusedDocks();
        layout()->activate();
    }
    m_sizesBeforeMiddle = saved.middleSizes;
    m_splitLengthsBeforeFold = saved.sideSplits;
    restoreProjectLayoutNavigation(saved.state);
    QPointer<QWidget> const focus = saved.focus;
    m_workspacePreview.reset();
    refreshWorkspaceShelf();
    if (restoreFocus && focus)
        QTimer::singleShot(0, this, [this, focus] {
            if (m_workspacePreview || !focus || !focus->isVisible() || QApplication::activeModalWidget() || QApplication::activePopupWidget())
                return;
            QWidget* const active = QApplication::activeWindow();
            QWidget* const target = focus->window();
            // Floating docks can take activation while Qt puts them back. Return the
            // keyboard to the old view without activating Eclipse over another app.
            bool const owned = active && (active == this || active->parentWidget() == this
                                          || m_docks.contains(qobject_cast<QDockWidget*>(active)));
            if (owned) {
                if (active != target)
                    target->activateWindow();
                if (auto* const handle = target->windowHandle())
                    handle->requestActivate();
            }
            focus->setFocus(Qt::OtherFocusReason);
        });
    statusBar()->clearMessage();
    return true;
}

void MainWindow::onShowWorkspaces(QMenu* menu)
{
    menu->clear();
    QAction* const layoutEnd = menu->addSeparator();
    if (builtinWorkspaces().contains(m_workspace)) {
        QAction* const preview = menu->addAction(m_workspacePreview ? tr("&Restore My Layout") : tr("&Preview Preset Defaults"));
        preview->setObjectName(QStringLiteral("PreviewPresetDefaults"));
        preview->setToolTip(m_workspacePreview ? tr("Return to your arrangement without saving the preview")
                                             : tr("Try this workspace's defaults without replacing your arrangement"));
        connect(preview, &QAction::triggered, this, &MainWindow::toggleWorkspacePreview);
    }
    QAction* const save = menu->addAction(tr("Save Workspace"));
    save->setObjectName(QStringLiteral("SaveWorkspace"));
    save->setEnabled(!m_workspacePreview);
    connect(save, &QAction::triggered, this, &MainWindow::onActionSaveWorkspace);
    QAction* const saveAs = menu->addAction(tr("Save Workspace As..."));
    saveAs->setEnabled(!m_workspacePreview);
    connect(saveAs, &QAction::triggered, this, &MainWindow::onActionSaveWorkspaceAs);
    connect(menu->addAction(tr("Workspace Manager...")), &QAction::triggered, this, &MainWindow::onActionWorkspaceManager);
    QAction* const remove = menu->addAction(tr("Delete Workspace"));
    remove->setEnabled(!builtinWorkspaces().contains(m_workspace));
    connect(remove, &QAction::triggered, this, &MainWindow::onActionDeleteWorkspace);

    // Distinguish names that read like commands without renaming any saved layout.
    QSet<QString> commandNames;
    for (QAction const* action : menu->actions()) {
        if (action->isSeparator())
            continue;
        QString const marked = action->text();
        QString caption;
        for (qsizetype i = 0; i < marked.size(); ++i) {
            if (marked[i] != u'&')
                caption += marked[i];
            else if (i + 1 < marked.size() && marked[i + 1] == u'&')
                caption += marked[++i];
        }
        commandNames.insert(caption.toCaseFolded());
    }
    QStringList const names = workspaces();
    QSet<QString> usedLabels = commandNames;
    for (QString const& name : names)
        usedLabels.insert(name.toCaseFolded());
    for (QString const& name : names) {
        QString label = name;
        if (commandNames.contains(name.toCaseFolded())) {
            QString const qualified = tr("%1 (Saved workspace)").arg(name);
            label = qualified;
            for (int suffix = 2; usedLabels.contains(label.toCaseFolded()); ++suffix)
                label = tr("%1 %2").arg(qualified, QString::number(suffix));
            usedLabels.insert(label.toCaseFolded());
        }
        auto* const a = new QAction(label.replace(u'&', QStringLiteral("&&")), menu);
        a->setCheckable(true);
        a->setChecked(name == m_workspace);
        connect(a, &QAction::triggered, this, [this, name] { switchWorkspace(name); });
        menu->insertAction(layoutEnd, a);
    }
}

void MainWindow::onActionSaveWorkspaceAs()
{
    if (m_workspacePreview)
        return;
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("Save Workspace As"), tr("Name:"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty() || name.contains(QLatin1Char('/')))
        return;

    // Match the case rules of the native settings keys, keeping the saved name.
#ifdef Q_OS_WIN
    constexpr auto nameCase = Qt::CaseInsensitive;
#else
    constexpr auto nameCase = Qt::CaseSensitive;
#endif
    auto const names = workspaces();
    auto const existing = std::find_if(names.cbegin(), names.cend(), [&name](QString const& known) {
        return known.compare(name, nameCase) == 0;
    });
    if (existing != names.cend())
        name = *existing;

    QSettings store = settings();
    QString const key = QStringLiteral("workspaces/") + name;
    if (store.contains(key)) {
        QString const source = m_workspace;
        auto const saved = store.value(key);
        QMessageBox confirm(QMessageBox::Question, tr("Replace Workspace Layout"),
                            tr("Replace the saved layout for \"%1\"?").arg(name), QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        auto* const replace = confirm.addButton(tr("Replace"), QMessageBox::AcceptRole);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.setEscapeButton(QMessageBox::Cancel);
        confirm.exec();
        if (confirm.clickedButton() != replace)
            return;
        store.sync();
        if (m_workspace != source || m_workspacePreview || !store.contains(key) || store.value(key) != saved) {
            statusBar()->showMessage(tr("The workspace changed while you were deciding. Nothing was replaced."), 5500);
            return;
        }
    }
    QByteArray const layout = expandedWorkspaceSnapshot(true);
    if (!layout.isEmpty()) {
        store.setValue(key, layout);
        if (store.status() == QSettings::NoError)
            writeWorkspaceExtras(store, name, m_cameraWindow, cameraDockArea(),
                                 findChild<QWidget*>(QStringLiteral("DrawingWindow"), Qt::FindDirectChildrenOnly));
        store.sync();
    }
    if (layout.isEmpty() || store.status() != QSettings::NoError || store.value(key).toByteArray() != layout) {
        statusBar()->showMessage(tr("Could not save the workspace layout."), 5500);
        return;
    }

    // The saved packet opens folded panes; the unchanged live arrangement stays folded.
    m_workspace = name;
    markWorkspaceClean();
    m_explicitWorkspaceSnapshot.reset();
    // Automatic saves embed Camera, so only reuse a packet with its ordinary central layout.
    if (!m_middleCollapsed && !m_cameraDock && !m_cameraWindow && layout != m_cleanWorkspace)
        m_explicitWorkspaceSnapshot = std::make_unique<ExplicitWorkspaceSnapshot>(
            ExplicitWorkspaceSnapshot{m_workspace, layout, liveWorkspaceFingerprint()});
    refreshWorkspaceBox();
}

void MainWindow::onActionDeleteWorkspace()
{
    if (builtinWorkspaces().contains(m_workspace))
        return;
    settings().remove(QStringLiteral("workspaces/") + m_workspace);
    m_workspace = QStringLiteral("Default");
    loadWorkspace(m_workspace);
    refreshWorkspaceBox();
}

void MainWindow::restoreWorkspace()
{
    if (!restoreWorkspacePreview())
        return;
    QSettings s = settings();
    // The first time, the window fills the screen.
    if (!restoreGeometry(s.value(QStringLiteral("window/geometry")).toByteArray()))
        setWindowState(windowState() | Qt::WindowMaximized);
    if (!isVisible()) {
        m_restoreWorkspacePending = true;
        return;
    }
    bool const firstRestore = !m_persistWorkspaces;
    m_persistWorkspaces = true;
    applyPreferences();
    // Preferences: the drawing tool in hand to begin with.
    QString const first = s.value(QStringLiteral("prefs/initialTool"), QStringLiteral("ToolBrush")).toString();
    if (QAction* const tool = first.startsWith(QLatin1String("Tool")) ? m_actions->action(first) : nullptr; tool && !tool->isChecked())
        tool->trigger();
    QString const name = s.value(QStringLiteral("window/workspace"), QStringLiteral("Default")).toString();
    m_workspace = workspaces().contains(name) ? name : QStringLiteral("Default");
    loadWorkspace(m_workspace, !firstRestore);
    refreshWorkspaceBox();
    holdBackFloating();
    if (firstRestore) {
        // Capture the restored arrangement before the window can receive any user input.
        markWorkspaceClean();
        if (isMaximized() && !isMinimized() && windowHandle() && !windowHandle()->isExposed())
            m_startupWorkspaceSizing = StartupWorkspaceSizing::AwaitNativeResize;
    }
}

void MainWindow::holdBackFloating()
{
    if (!isVisible()) {
        for (QDockWidget* const dock : findChildren<QDockWidget*>())
            if (dock->isFloating() && dock->isVisible()) {
                dock->hide();
                m_heldBack.push_back(dock);
            }
        for (QToolBar* const bar : findChildren<QToolBar*>())
            if (bar->isFloating() && bar->isVisible()) {
                bar->hide();
                m_heldBack.push_back(bar);
            }
    }
}

void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    bool const restored = std::exchange(m_restoreWorkspacePending, false);
    if (restored)
        restoreWorkspace();
    // Windows that do not restore a workspace still start with their shown arrangement.
    if (m_cleanWorkspace.isEmpty())
        QTimer::singleShot(0, this, [this] { markWorkspaceClean(); });
    // The floating panels held back until now come out with it.
    QVector<QPointer<QWidget>> const held = std::exchange(m_heldBack, {});
    for (QPointer<QWidget> const& w : held)
        if (w)
            w->show();
    if (restored && !held.isEmpty())
        markWorkspaceClean();
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
    bool const keepClean = std::exchange(m_startupWorkspaceSizing, StartupWorkspaceSizing::None)
        == StartupWorkspaceSizing::KeepClean && event->spontaneous() && isMaximized();
    QMainWindow::resizeEvent(event);
    if (keepClean)
        markWorkspaceClean();
}

void MainWindow::onActionRestoreDefaultWorkspace()
{
    if (m_workspacePreview) {
        statusBar()->showMessage(tr("Restore My Layout before resetting the workspace."), 4500);
        return;
    }
    expandAllSides();
    // Forget what the user did to the current workspace.
    settings().remove(QStringLiteral("workspaces/") + m_workspace);
    applyBuiltinWorkspace(builtinWorkspaces().contains(m_workspace) ? m_workspace : QStringLiteral("Default"));
}
