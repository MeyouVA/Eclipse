#pragma once

#include <algorithm>

#include <QAction>
#include <QGuiApplication>
#include <QMenu>
#include <QScreen>

namespace work_area_popup {

enum class Overflow { Clipped, UnreachableCommand };

inline void enableScrolling(QMenu& menu, QString const& popupName)
{
    menu.setObjectName(popupName);
    menu.setStyleSheet(QStringLiteral("QMenu#%1 { menu-scrollable: 1; }").arg(popupName));
}

inline void fitToWorkArea(QMenu& menu, QPoint const& anchor, QString const& popupName,
                          QMenu* commandOwner = nullptr, Overflow overflow = Overflow::Clipped)
{
    QScreen const* const screen = QGuiApplication::screenAt(anchor);
    if (!screen)
        return;
    int const workWidth = screen->availableGeometry().width();
    QObject::connect(&menu, &QMenu::aboutToShow, &menu, [&menu, workWidth, popupName, commandOwner, overflow] {
        // Qt has chosen the popup's screen by now. Avoid clipping whole columns.
        if (menu.sizeHint().width() <= workWidth)
            return;
        if (overflow == Overflow::UnreachableCommand) {
            auto const actions = menu.actions();
            if (std::none_of(actions.cbegin(), actions.cend(), [&](QAction* action) {
                    return action->isVisible() && action->isEnabled() && !action->isSeparator()
                        && menu.actionGeometry(action).left() >= workWidth;
                }))
                return;
        }
        // Options also holds a copy of its commands. Let only the shown popup receive wheel input.
        if (commandOwner)
            commandOwner->hide();
        enableScrolling(menu, popupName);
    });
}

} // namespace work_area_popup
