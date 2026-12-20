// Eclipse - the snapping controls of a view's toolbar.
#include "canvas/SnapControls.h"

#include "actions/manager/ActionManager.h"
#include "actions/theme/Theme.h"
#include "canvas/Canvas.h"

#include <QActionGroup>
#include <QApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSettings>
#include <QSignalBlocker>
#include <QToolButton>

namespace {

QString const kMoveOn = QStringLiteral("Snapping/MoveOn");
QString const kMoveStep = QStringLiteral("Snapping/MoveStep");
QString const kAngleOn = QStringLiteral("Snapping/AngleOn");
QString const kAngleStep = QStringLiteral("Snapping/AngleStep");

QSettings snapSettings()
{
    // These view aids are shared by Animation and Storyboard in the same user profile.
    return QSettings(QStringLiteral("Eclipse"), QStringLiteral("Eclipse"));
}

QString number(double v)
{
    return QString::number(v, 'g', 6);
}

} // namespace

QList<double> SnapControls::moveSteps()
{
    return {1, 2, 5, 10, 20, 25, 50, 100, 200, 500};
}

QList<double> SnapControls::angleSteps()
{
    return {1, 5, 10, 15, 22.5, 30, 45, 60, 90};
}

SnapControls::SnapControls(Canvas* canvas, QWidget* parent) : QWidget(parent), m_canvas(canvas)
{
    setObjectName(QStringLiteral("SnapControls"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(4, 0, 4, 0);
    row->setSpacing(0);
    m_move = toggle(QStringLiteral("SnapMoveToggle"), QStringLiteral("art/snapgrid"),
                    tr("Snap movement to the grid. Hold Ctrl while dragging to temporarily switch snapping on or off."));
    m_move->setAccessibleName(tr("Grid snapping"));
    m_moveStep = chooser(QStringLiteral("SnapMoveStep"), tr("Grid spacing in scene units. Choosing a size turns on grid snapping."));
    m_angle = toggle(QStringLiteral("SnapAngleToggle"), QStringLiteral("tool/rotate"),
                     tr("Snap turns to even steps. Hold Ctrl while dragging to temporarily switch snapping on or off."));
    m_angle->setAccessibleName(tr("Rotation snapping"));
    m_angleStep = chooser(QStringLiteral("SnapAngleStep"), tr("Rotation step in degrees. Choosing a step turns on rotation snapping."));
    for (QToolButton* b : {m_move, m_moveStep})
        row->addWidget(b);
    row->addSpacing(4);
    for (QToolButton* b : {m_angle, m_angleStep})
        row->addWidget(b);

    auto fill = [this](QToolButton* button, QList<double> const& steps, bool degrees) {
        auto* menu = new QMenu(button);
        auto* group = new QActionGroup(menu);
        for (double step : steps) {
            QAction* const a = menu->addAction(degrees ? QStringLiteral("%1°").arg(number(step)) : number(step));
            a->setCheckable(true);
            a->setData(step);
            group->addAction(a);
            connect(a, &QAction::triggered, this, [this, step, degrees] {
                if (!m_canvas)
                    return;
                QSettings settings = snapSettings();
                if (degrees) {
                    m_canvas->setAngleSnapStep(step);
                    m_canvas->setAngleSnap(true);
                    settings.setValue(kAngleStep, step);
                    settings.setValue(kAngleOn, true);
                } else {
                    m_canvas->setMoveSnapStep(step);
                    m_canvas->setMoveSnap(true);
                    settings.setValue(kMoveStep, step);
                    settings.setValue(kMoveOn, true);
                }
            });
        }
        button->setMenu(menu);
    };
    fill(m_moveStep, moveSteps(), false);
    fill(m_angleStep, angleSteps(), true);
    connect(m_move, &QToolButton::toggled, this, [this](bool on) {
        if (m_canvas) {
            m_canvas->setMoveSnap(on);
            snapSettings().setValue(kMoveOn, on);
        }
    });
    connect(m_angle, &QToolButton::toggled, this, [this](bool on) {
        if (m_canvas) {
            m_canvas->setAngleSnap(on);
            snapSettings().setValue(kAngleOn, on);
        }
    });
    if (canvas) {
        QSettings settings = snapSettings();
        canvas->setMoveSnapStep(settings.value(kMoveStep, canvas->moveSnapStep()).toDouble());
        canvas->setMoveSnap(settings.value(kMoveOn, canvas->moveSnap()).toBool());
        canvas->setAngleSnapStep(settings.value(kAngleStep, canvas->angleSnapStep()).toDouble());
        canvas->setAngleSnap(settings.value(kAngleOn, canvas->angleSnap()).toBool());
        connect(canvas, &Canvas::snapSettingsChanged, this, &SnapControls::refreshState);
    }
    refreshState();
}

void SnapControls::setButtonIconSize(QSize size)
{
    for (QToolButton* b : {m_move, m_angle})
        b->setIconSize(size);
}

void SnapControls::keepCanvasTextFocusOnClick()
{
    // A view aid should not send the next typed character to a window shortcut.
    // Explicit keyboard traversal and clicks outside the active editor stay native.
    auto const syncPolicy = [this](QWidget*, QWidget* focused) {
        if (!m_canvas)
            return;
        bool const editing = focused && focused == m_canvas->textEntryEditor()
            && focused->isVisible() && focused->isEnabled();
        for (QToolButton* button : {m_move, m_moveStep, m_angle, m_angleStep})
            button->setFocusPolicy(editing ? Qt::TabFocus : Qt::StrongFocus);
    };
    connect(qApp, &QApplication::focusChanged, this, syncPolicy);
    syncPolicy(nullptr, QApplication::focusWidget());
}

QToolButton* SnapControls::toggle(QString const& name, QString const& icon, QString const& tip)
{
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    b->setCheckable(true);
    b->setAutoRaise(true);
    b->setIcon(Theme::icon(ActionManager::defaultDirectory(), icon));
    b->setIconSize(QSize(20, 20));
    b->setToolTip(tip);
    b->setAccessibleDescription(tip);
    b->setFocusPolicy(Qt::StrongFocus);
    return b;
}

QToolButton* SnapControls::chooser(QString const& name, QString const& tip)
{
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    b->setAutoRaise(true);
    b->setPopupMode(QToolButton::InstantPopup);
    b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    b->setToolTip(tip);
    b->setAccessibleDescription(tip);
    b->setFocusPolicy(Qt::StrongFocus);
    b->setMinimumWidth(40);
    return b;
}

void SnapControls::refreshState()
{
    if (!m_canvas)
        return;
    QSignalBlocker const a(m_move), b(m_angle);
    m_move->setChecked(m_canvas->moveSnap());
    m_angle->setChecked(m_canvas->angleSnap());
    m_moveStep->setText(number(m_canvas->moveSnapStep()));
    m_moveStep->setAccessibleName(tr("Grid size: %1 scene units").arg(number(m_canvas->moveSnapStep())));
    m_angleStep->setAccessibleName(tr("Rotation step: %1 degrees").arg(number(m_canvas->angleSnapStep())));
    m_angleStep->setText(QStringLiteral("%1°").arg(number(m_canvas->angleSnapStep())));
    for (QToolButton* chooser : {m_moveStep, m_angleStep})
        for (QAction* action : chooser->menu()->actions())
            action->setChecked(qFuzzyCompare(action->data().toDouble(), chooser == m_moveStep ? m_canvas->moveSnapStep() : m_canvas->angleSnapStep()));
}
