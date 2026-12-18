#pragma once

#include <algorithm>
#include <QComboBox>
#include <QCoreApplication>
#include <QLayout>
#include <QScreen>
#include <QWidget>

namespace camera_render_footer {

inline QWidget* inlineControls(QWidget* status)
{
    return status ? status->findChild<QWidget*>(QStringLiteral("RenderViewControls"), Qt::FindDirectChildrenOnly) : nullptr;
}

inline void update(QWidget* panel, QWidget* floating, bool rendering)
{
    QWidget* const status = panel ? panel->findChild<QWidget*>(QStringLiteral("CameraStatusBar")) : nullptr;
    QWidget* const controls = inlineControls(status);
    if (!controls)
        return;

    bool compact = false;
    if (rendering && floating && floating->screen() && status->layout()) {
        // Compare the full inline minimum even when the group is currently hidden.
        int width = status->layout()->minimumSize().width();
        if (controls->isHidden())
            width += controls->minimumSizeHint().width() + std::max(0, status->layout()->spacing());
        for (QWidget* at = status->parentWidget(); at; at = at->parentWidget()) {
            if (auto const* layout = at->layout()) {
                QMargins const margin = layout->contentsMargins();
                width += margin.left() + margin.right();
            }
            if (at == floating)
                break;
        }
        width += std::max(0, floating->frameGeometry().width() - floating->width());
        compact = width > floating->screen()->availableGeometry().width();
    }
    controls->setVisible(rendering && !compact);
    if (auto* const mode = status->findChild<QComboBox*>(QStringLiteral("ViewMode"), Qt::FindDirectChildrenOnly)) {
        QString const baseHelp = mode->property("displayModeHelp").toString();
        QString const hint = compact ? QCoreApplication::translate("MainWindow", "Render controls are in Camera Options on this display.") : QString();
        mode->setToolTip(hint.isEmpty() ? baseHelp : baseHelp + QLatin1Char('\n') + hint);
        mode->setAccessibleDescription(hint);
    }
}

} // namespace camera_render_footer
