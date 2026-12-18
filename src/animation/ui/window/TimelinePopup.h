#pragma once

#include <QGuiApplication>
#include <QMenu>
#include <QScreen>

namespace timeline_popup {

inline void fitToWorkArea(QMenu& menu, QPoint const& anchor, QMenu* commandOwner = nullptr)
{
    QScreen const* const screen = QGuiApplication::screenAt(anchor);
    if (!screen)
        return;
    int const workWidth = screen->availableGeometry().width();
    QObject::connect(&menu, &QMenu::aboutToShow, &menu, [&menu, workWidth, commandOwner] {
        // Qt has chosen the popup's screen by now. Avoid clipping whole columns.
        if (menu.sizeHint().width() > workWidth) {
            // Options also holds a copy of its commands. Let only the shown popup receive wheel input.
            if (commandOwner)
                commandOwner->hide();
            menu.setObjectName(QStringLiteral("TimelineContextPopup"));
            menu.setStyleSheet(QStringLiteral("QMenu#TimelineContextPopup { menu-scrollable: 1; }"));
        }
    });
}

} // namespace timeline_popup
