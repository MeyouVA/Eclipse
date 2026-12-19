// Eclipse - the main window: the arrows that fold the side panels away and back.
#include "animation/ui/window/MainWindow.h"

#include <QMouseEvent>
#include <QComboBox>
#include <QLocale>
#include <QDockWidget>
#include <QToolButton>
#include <QMenu>
#include <QToolBar>
#include <algorithm>
#include <numeric>

#include "actions/manager/ActionManager.h"
#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include "canvas/Canvas.h"
#include "animation/ui/panels/LayerPanel.h"
#include "animation/ui/io/MovieExport.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/window/CollapseHandle.h"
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

static bool cameraBelongsInMiddle(QWidget const* floating, QDockWidget const* docked)
{
    return !floating && !docked;
}

static Qt::DockWidgetArea areaOfSide(int side)
{
    return side == 0 ? Qt::LeftDockWidgetArea : side == 1 ? Qt::RightDockWidgetArea : side == 2 ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea;
}

static QList<int> sideSplitLengths(QList<QDockWidget*> const& front, bool vertical)
{
    if (front.size() < 2)
        return {};
    QRect const first = front.first()->geometry();
    QList<int> lengths;
    for (QDockWidget const* const dock : front) {
        QRect const r = dock->geometry();
        // Only restore a single line of peers, not a nested grid or a hidden tab.
        if (r.isEmpty() || dock->visibleRegion().isEmpty()
            || (vertical ? r.left() != first.left() || r.width() != first.width()
                         : r.top() != first.top() || r.height() != first.height()))
            return {};
        lengths << (vertical ? r.height() : r.width());
    }
    return lengths;
}

static void restoreSideSplit(QMainWindow& window, QList<QDockWidget*> const& front, QList<int> wanted, bool vertical)
{
    window.layout()->activate();
    QList<int> const current = sideSplitLengths(front, vertical);
    if (current.size() != wanted.size() || current == wanted)
        return;

    // If the available length changed while folded, restore the proportions within the new space.
    int const oldTotal = std::accumulate(wanted.cbegin(), wanted.cend(), 0);
    int const available = std::accumulate(current.cbegin(), current.cend(), 0);
    int running = 0, previous = 0;
    for (int& length : wanted) {
        running += length;
        int const scaled = qRound(running * (available / double(oldTotal)));
        length = scaled - previous;
        previous = scaled;
    }
    if (current == wanted)
        return;
    Qt::Orientation const direction = vertical ? Qt::Vertical : Qt::Horizontal;
    window.resizeDocks(front, wanted, direction);
    window.layout()->activate();

    // Correct Qt's rounding once so repeated folds do not move the separator a pixel each time.
    QList<int> const applied = sideSplitLengths(front, vertical);
    if (applied.size() != wanted.size() || applied == wanted)
        return;
    QList<int> corrected;
    for (qsizetype i = 0; i < wanted.size(); ++i) {
        int const difference = wanted[i] - applied[i];
        if (qAbs(difference) > 1 || wanted[i] + difference < 1)
            return;
        corrected << wanted[i] + difference;
    }
    if (std::accumulate(corrected.cbegin(), corrected.cend(), 0) == available) {
        window.resizeDocks(front, corrected, direction);
        window.layout()->activate();
    }
}

void MainWindow::createCollapseArrows()
{
    static char const* const kNames[SideCount] = {"CollapseLeft", "CollapseRight", "CollapseTop", "CollapseBottom"};
    for (int side = 0; side < SideCount; ++side) {
        CollapseHandle* const handle = new CollapseHandle(this);
        handle->setObjectName(QLatin1String(kNames[side]));
        handle->setStacked(side == TopSide || side == BottomSide);
        connect(handle, &CollapseHandle::pressed, this, [this, side](bool second) { pressSide(side, second); });
        handle->hide();
        m_collapse[side] = handle;
    }
    placeCollapseArrows();
}

void MainWindow::placeCollapseArrows()
{
    QWidget* const middle = centralWidget();
    if (!middle || !m_collapse[0] || m_collapsing)
        return;
    QRect const c = middle->geometry();
    bool const hasMiddleCamera = cameraBelongsInMiddle(m_cameraWindow, m_cameraDock);
    auto describe = [](QToolButton* button, QString const& label) {
        button->setToolTip(label);
        button->setAccessibleName(label);
    };
    for (int side = 0; side < SideCount; ++side) {
        // Open: some panel on that side is there to be seen (in front or behind a tab).
        bool open = false;
        QRect panels;
        for (QDockWidget* const d : std::as_const(m_docks)) {
            if (dockWidgetArea(d) == areaOfSide(side) && !d->isHidden() && !d->isFloating()) {
                open = true;
                if (!d->visibleRegion().isEmpty())
                    panels |= d->geometry();        // (one behind another on its tabs is not where it says it is)
            }
        }
        // Panels brought back some other way: there is nothing left for the arrows to bring back.
        if (open) {
            m_collapsed[side].clear();
            m_collapsedFront[side].clear();
            m_splitLengthsBeforeFold[side].clear();
        }
        CollapseHandle* const handle = m_collapse[side];
        bool const folded = !m_collapsed[side].isEmpty();
        if (!open && !folded) {
            handle->hide();
            continue;
        }
        // Each arrow pushes the line between the panels and the middle view its own way.
        bool const sideIsSecond = side == RightSide || side == BottomSide;       // the panels lie right of, or below, that line
        // A detached Camera leaves no middle view for this arrow to restore.
        bool const towardSide = m_middleCollapsed ? hasMiddleCamera : open;
        bool const towardMiddle = folded || !m_middleCollapsed;
        handle->setArrowsEnabled(sideIsSecond ? towardMiddle : towardSide, sideIsSecond ? towardSide : towardMiddle);
        QString const sideTip = !towardSide ? QString()
            : m_middleCollapsed ? tr("Show Camera in the middle") : tr("Hide the panels on this side");
        QString const middleTip = !towardMiddle ? QString()
            : folded ? tr("Show the panels on this side again")
            : hasMiddleCamera ? tr("Hide Camera in the middle") : tr("Hide the middle view");
        describe(handle->first(), sideIsSecond ? middleTip : sideTip);
        describe(handle->second(), sideIsSecond ? sideTip : middleTip);
        if (!towardSide && !towardMiddle) {
            handle->hide();
            continue;
        }
        // Just inside the edge of the middle view, half way along it; with the middle view folded away, at the edge of the panels.
        QSize const size = handle->handleSize();
        int const thick = std::min(size.width(), size.height());
        QRect at(QPoint(0, 0), size);
        if (!m_middleCollapsed) {
            if (side == LeftSide)
                at.moveTo(c.left(), c.center().y() - size.height() / 2);
            else if (side == RightSide)
                at.moveTo(c.right() - thick + 1, c.center().y() - size.height() / 2);
            else if (side == TopSide)
                at.moveTo(c.center().x() - size.width() / 2, c.top());
            else
                at.moveTo(c.center().x() - size.width() / 2, c.bottom() - 3);       // over the gap below, clear of the messages along the bottom of the view
        } else if (open && !panels.isEmpty()) {
            if (side == LeftSide)
                at.moveTo(panels.right() - thick + 1, panels.center().y() - size.height() / 2);
            else if (side == RightSide)
                at.moveTo(panels.left(), panels.center().y() - size.height() / 2);
            else if (side == TopSide)
                at.moveTo(panels.center().x() - size.width() / 2, panels.bottom() - thick + 1);
            else
                at.moveTo(panels.center().x() - size.width() / 2, panels.top());
        } else {
            // Neither is there: at the edge of the window.
            if (side == LeftSide)
                at.moveTo(0, height() / 2 - size.height() / 2);
            else if (side == RightSide)
                at.moveTo(width() - thick, height() / 2 - size.height() / 2);
            else if (side == TopSide)
                at.moveTo(width() / 2 - size.width() / 2, c.top());
            else
                at.moveTo(width() / 2 - size.width() / 2, height() - thick);
        }
        // Never off the window: with nothing beyond that edge it stands just inside it.
        if (at.bottom() > height() - 1)
            at.moveBottom(height() - 1);
        if (at.right() > width() - 1)
            at.moveRight(width() - 1);
        handle->setGeometry(at);
        handle->show();
        handle->raise();
    }
    placeBetweenArrows();
}

void MainWindow::placeBetweenArrows()
{
    // A fold whose panels came back some other way, or whose neighbour is gone, is a fold no more.
    for (int i = int(m_folds.size()) - 1; i >= 0; --i) {
        Fold const& fold = m_folds[i];
        bool gone = !m_docks.contains(fold.anchor) || fold.anchor->isFloating();
        for (QDockWidget* const d : fold.docks)
            gone = gone || !m_docks.contains(d) || !d->isHidden();
        if (!gone && fold.anchor->isHidden()) {
            // (The neighbour hidden with its whole side comes back with it: the fold waits.)
            bool waits = false;
            for (int side = 0; side < SideCount; ++side)
                waits = waits || m_collapsed[side].contains(fold.anchor);
            gone = !waits;
        }
        if (gone)
            m_folds.removeAt(i);
    }
    struct Placed {
        BetweenSpot spot;
        QPoint centre;
        bool stacked;
    };
    QList<Placed> placed;
    // The panels in front, and every two of them that lie against each other on the same side.
    QList<QDockWidget*> fronts;
    for (QDockWidget* const d : std::as_const(m_docks))
        if (!d->isHidden() && !d->isFloating() && dockWidgetArea(d) != Qt::NoDockWidgetArea && !d->visibleRegion().isEmpty())
            fronts << d;
    auto foldAt = [this](QDockWidget* a, QDockWidget* b, bool stacked) {
        for (Fold const& fold : std::as_const(m_folds))
            if (fold.stacked == stacked && ((fold.anchor == b && fold.before) || (fold.anchor == a && !fold.before)))
                return true;
        return false;
    };
    int const reach = 40, least = 60;
    for (QDockWidget* const a : std::as_const(fronts)) {
        for (QDockWidget* const b : std::as_const(fronts)) {
            if (a == b || dockWidgetArea(a) != dockWidgetArea(b))
                continue;
            QRect const ra = a->geometry(), rb = b->geometry();
            int const gapDown = rb.top() - ra.bottom(), gapAcross = rb.left() - ra.right();
            int const from = std::max(ra.left(), rb.left()), to = std::min(ra.right(), rb.right());
            int const top = std::max(ra.top(), rb.top()), bottom = std::min(ra.bottom(), rb.bottom());
            if (gapDown >= -2 && gapDown <= reach && to - from > least) {
                if (!foldAt(a, b, true))
                    placed.push_back({{a, b, -1}, QPoint((from + to) / 2, ra.bottom() + gapDown / 2), true});
            } else if (gapAcross >= -2 && gapAcross <= reach && bottom - top > least) {
                if (!foldAt(a, b, false))
                    placed.push_back({{a, b, -1}, QPoint(ra.right() + gapAcross / 2, (top + bottom) / 2), false});
            }
        }
    }
    // The folds: by the edge of the neighbour the folded panel lay against.
    for (int i = 0; i < m_folds.size(); ++i) {
        Fold const& fold = m_folds[i];
        if (fold.anchor->isHidden())
            continue;
        auto* visibleAnchor = fold.anchor;
        if (!fronts.contains(visibleAnchor)) {
            // A background tab is parked outside the window. Use the front
            // of its exact dock group for placement, not as the restore target.
            auto const peers = tabifiedDockWidgets(fold.anchor);
            auto const active = std::find_if(peers.cbegin(), peers.cend(), [&fronts](QDockWidget* dock) { return fronts.contains(dock); });
            if (active == peers.cend())
                continue;
            visibleAnchor = *active;
        }
        QRect const r = visibleAnchor->geometry();
        QPoint const centre = fold.stacked ? QPoint(r.center().x(), fold.before ? r.top() + 4 : r.bottom() - 4)
                                           : QPoint(fold.before ? r.left() + 4 : r.right() - 4, r.center().y());
        placed.push_back({{fold.anchor, nullptr, i}, centre, fold.stacked});
    }
    while (m_betweenHandles.size() < placed.size()) {
        CollapseHandle* const handle = new CollapseHandle(this);
        handle->setObjectName(QStringLiteral("CollapseBetween"));
        int const index = int(m_betweenHandles.size());
        connect(handle, &CollapseHandle::pressed, this, [this, index](bool second) { pressBetween(index, second); });
        m_betweenHandles.push_back(handle);
    }
    auto describeRestore = [](QToolButton* button, QString const& name, QString const& description = {}) {
        if (button->accessibleName() != name)
            button->setAccessibleName(name);
        if (button->accessibleDescription() != description)
            button->setAccessibleDescription(description);
    };
    m_betweenSpots.clear();
    for (int i = 0; i < m_betweenHandles.size(); ++i) {
        CollapseHandle* const handle = m_betweenHandles[i];
        if (i >= placed.size()) {
            describeRestore(handle->first(), {});
            describeRestore(handle->second(), {});
            handle->hide();
            continue;
        }
        Placed const& one = placed[i];
        m_betweenSpots.push_back(one.spot);
        handle->setStacked(one.stacked);
        if (one.spot.fold >= 0) {
            // Only the arrow that points away from the folded panel has something to do: it brings it back.
            Fold const& fold = m_folds[one.spot.fold];
            bool const before = fold.before;
            handle->setArrowsEnabled(!before, before);
            auto* const restore = before ? handle->second() : handle->first();
            auto* const unavailable = before ? handle->first() : handle->second();
            restore->setToolTip(tr("Show the hidden panel again"));
            unavailable->setToolTip(QString());

            QStringList names;
            for (QDockWidget* dock : fold.docks)
                if (m_docks.contains(dock) && !dock->isFloating())
                    names << dock->windowTitle();
            QString const name = names.isEmpty() ? QString() : tr("Restore %1").arg(QLocale().createSeparatedList(names));
            describeRestore(restore, name, names.size() > 1 ? tr("Show the hidden panels again") : QString());
            describeRestore(unavailable, {});
        } else {
            handle->setArrowsEnabled(true, true);
            handle->first()->setToolTip(one.stacked ? tr("Hide the panel above") : tr("Hide the panel on the left"));
            handle->second()->setToolTip(one.stacked ? tr("Hide the panel below") : tr("Hide the panel on the right"));
            describeRestore(handle->first(), {});
            describeRestore(handle->second(), {});
        }
        QSize const size = handle->handleSize();
        QRect at(one.centre - QPoint(size.width() / 2, size.height() / 2), size);
        at.moveLeft(std::clamp(at.left(), 0, std::max(0, width() - size.width())));
        at.moveTop(std::clamp(at.top(), 0, std::max(0, height() - size.height())));
        handle->setGeometry(at);
        handle->show();
        handle->raise();
    }
}

void MainWindow::pressSide(int side, bool second)
{
    if (side < 0 || side >= SideCount)
        return;
    bool open = false;
    for (QDockWidget* const d : std::as_const(m_docks))
        open = open || (dockWidgetArea(d) == areaOfSide(side) && !d->isHidden() && !d->isFloating());
    bool const sideIsSecond = side == RightSide || side == BottomSide;
    if (second == sideIsSecond) {
        // Towards the panels: the middle view comes back, or the panels go.
        if (m_middleCollapsed)
            setMiddleCollapsed(false);
        else if (open)
            toggleSide(side, true);
    } else {
        // Towards the middle view: the panels come back, or the middle view goes.
        if (!open && !m_collapsed[side].isEmpty())
            toggleSide(side, true);
        else if (!m_middleCollapsed && open)
            setMiddleCollapsed(true);
    }
}

void MainWindow::setMiddleCollapsed(bool collapsed, bool cameraStaysOut)
{
    QWidget* const middle = centralWidget();
    if (!middle || collapsed == m_middleCollapsed
        || (!collapsed && !cameraStaysOut && !cameraBelongsInMiddle(m_cameraWindow, m_cameraDock)))
        return;     // (nothing to show in the middle while its view is out in a window, or among the panels)
    m_middleCollapsed = collapsed;
    m_collapsing = true;
    if (collapsed) {
        m_sizesBeforeMiddle.clear();
        for (QDockWidget* const d : std::as_const(m_docks))
            if (!d->isHidden() && !d->isFloating() && !d->visibleRegion().isEmpty())
                m_sizesBeforeMiddle.insert(d, d->size());
    }
    middle->setVisible(!collapsed);
    if (!collapsed) {
        // The panels go back to the size they had: across for those beside the middle view, up and down for those above and below it.
        QList<QDockWidget*> beside, above;
        QList<int> widths, heights;
        for (auto it = m_sizesBeforeMiddle.constBegin(); it != m_sizesBeforeMiddle.constEnd(); ++it) {
            QDockWidget* const d = it.key();
            if (!m_docks.contains(d) || d->isHidden() || d->isFloating())
                continue;
            Qt::DockWidgetArea const area = dockWidgetArea(d);
            if (area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea) {
                beside << d;
                widths << it.value().width();
            } else if (area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea) {
                above << d;
                heights << it.value().height();
            }
        }
        if (!beside.isEmpty())
            resizeDocks(beside, widths, Qt::Horizontal);
        if (!above.isEmpty())
            resizeDocks(above, heights, Qt::Vertical);
        m_sizesBeforeMiddle.clear();
    }
    m_collapsing = false;
    placeCollapseArrows();
    // (The panels take their new places a moment later.)
    QTimer::singleShot(0, this, [this] { placeCollapseArrows(); });
}

void MainWindow::pressBetween(int spot, bool second)
{
    if (spot < 0 || spot >= m_betweenSpots.size())
        return;
    BetweenSpot const what = m_betweenSpots[spot];
    m_collapsing = true;
    if (what.fold >= 0 && what.fold < m_folds.size()) {
        Fold const fold = m_folds[what.fold];
        if (second == fold.before) {
            m_folds.removeAt(what.fold);
            for (QDockWidget* const d : fold.docks)
                if (m_docks.contains(d) && !d->isFloating())
                    d->show();
            for (QDockWidget* const d : fold.front)
                if (m_docks.contains(d) && !d->isFloating())
                    d->raise();
            // The two get the room they had.
            if (!fold.front.isEmpty() && fold.size > 0 && fold.anchorSize > 0 && !fold.anchor->isHidden())
                resizeDocks({fold.front.first(), fold.anchor}, {fold.size, fold.anchorSize}, fold.stacked ? Qt::Vertical : Qt::Horizontal);
        }
    } else if (what.a && what.b) {
        // The panel the arrow points to goes, with those on its tabs; the arrows stay by the other.
        QDockWidget* const goes = second ? what.b : what.a;
        Fold fold;
        fold.anchor = second ? what.a : what.b;
        fold.before = !second;
        fold.stacked = m_betweenHandles[spot]->stacked();
        fold.docks << goes;
        fold.front << goes;
        fold.size = fold.stacked ? goes->height() : goes->width();
        fold.anchorSize = fold.stacked ? fold.anchor->height() : fold.anchor->width();
        for (QDockWidget* const d : tabifiedDockWidgets(goes))
            if (m_docks.contains(d) && !d->isHidden() && !d->isFloating())
                fold.docks << d;
        for (QDockWidget* const d : std::as_const(fold.docks))
            d->hide();
        m_folds.push_back(fold);
    }
    m_collapsing = false;
    placeCollapseArrows();
}

bool MainWindow::restorePanelFold(QDockWidget* dock)
{
    if (m_collapsing || !dock || !dock->isHidden() || dock->isFloating())
        return false;

    // A split fold can still be waiting for its neighbour's whole side to come back.
    QDockWidget* anchor = nullptr;
    for (Fold const& fold : std::as_const(m_folds))
        if (fold.docks.contains(dock)) {
            anchor = fold.anchor;
            break;
        }

    for (int side = 0; side < SideCount; ++side)
        if (m_collapsed[side].contains(dock) || (anchor && m_collapsed[side].contains(anchor))) {
            Qt::DockWidgetArea const area = areaOfSide(side);
            // Never fold an already open side if a previous restore left the record stale.
            if (std::none_of(m_docks.cbegin(), m_docks.cend(), [this, area](QDockWidget* panel) {
                    return dockWidgetArea(panel) == area && !panel->isFloating() && !panel->isHidden();
                }))
                toggleSide(side, true);
            break;
        }

    // Reopening a side rebuilds the split arrows and their indices.
    for (int i = 0; i < m_betweenSpots.size(); ++i) {
        int const index = m_betweenSpots[i].fold;
        if (index >= 0 && index < m_folds.size() && m_folds[index].docks.contains(dock)) {
            pressBetween(i, m_folds[index].before);
            break;
        }
    }
    return !dock->isHidden();
}

void MainWindow::toggleSide(int side, bool keepSplit)
{
    if (side < 0 || side >= SideCount)
        return;
    Qt::DockWidgetArea const area = areaOfSide(side);
    bool const vertical = side == LeftSide || side == RightSide;
    QList<QDockWidget*> there, front;
    for (QDockWidget* const d : std::as_const(m_docks)) {
        if (dockWidgetArea(d) != area || d->isHidden() || d->isFloating())
            continue;
        there << d;
        if (!d->visibleRegion().isEmpty())
            front << d;         // not behind another on its tabs (one behind counts as visible, but none of it is seen)
    }
    m_collapsing = true;
    if (!there.isEmpty()) {
        m_splitLengthsBeforeFold[side] = keepSplit ? sideSplitLengths(front, vertical) : QList<int>{};
        for (QDockWidget* const d : std::as_const(there))
            d->hide();
        m_collapsed[side] = there;
        m_collapsedFront[side] = front;
    } else {
        QList<QDockWidget*> const back = m_collapsed[side], inFront = m_collapsedFront[side];
        QList<int> wanted;
        wanted.swap(m_splitLengthsBeforeFold[side]);
        m_collapsed[side].clear();
        m_collapsedFront[side].clear();
        for (QDockWidget* const d : back)
            if (m_docks.contains(d) && !d->isFloating())
                d->show();
        for (QDockWidget* const d : inFront)
            if (m_docks.contains(d) && !d->isFloating())
                d->raise();
        // Only a user fold or explicit workspace snapshot keeps the remembered lengths.
        if (keepSplit && wanted.size() == inFront.size() && !wanted.isEmpty()
            && std::all_of(inFront.cbegin(), inFront.cend(), [this, area](QDockWidget* d) {
                   return m_docks.contains(d) && !d->isHidden() && !d->isFloating() && dockWidgetArea(d) == area;
               }))
            restoreSideSplit(*this, inFront, std::move(wanted), vertical);
    }
    m_collapsing = false;
    placeCollapseArrows();
}

void MainWindow::expandAllSides()
{
    setCameraFloating(false);
    setCameraDocked(Qt::NoDockWidgetArea);
    setMiddleCollapsed(false);
    expandFoldedSides();
}

void MainWindow::expandFoldedSides(bool keepSideSplits)
{
    for (int side = 0; side < SideCount; ++side)
        if (!m_collapsed[side].isEmpty())
            toggleSide(side, keepSideSplits);
    while (!m_folds.isEmpty()) {
        Fold const fold = m_folds.takeLast();
        for (QDockWidget* const d : fold.docks)
            if (m_docks.contains(d) && !d->isFloating())
                d->show();
        for (QDockWidget* const d : fold.front)
            if (m_docks.contains(d) && !d->isFloating())
                d->raise();
        if (keepSideSplits && fold.size > 0 && fold.anchorSize > 0) {
            QDockWidget* const panel = fold.front.value(0);
            // An explicit snapshot keeps the split's recorded proportions as well as its tabs.
            if (m_docks.contains(panel) && m_docks.contains(fold.anchor)
                && !panel->isFloating() && !fold.anchor->isFloating()
                && dockWidgetArea(panel) != Qt::NoDockWidgetArea && dockWidgetArea(panel) == dockWidgetArea(fold.anchor))
                restoreSideSplit(*this, {panel, fold.anchor}, {fold.size, fold.anchorSize}, fold.stacked);
        }
    }
    placeCollapseArrows();
}
