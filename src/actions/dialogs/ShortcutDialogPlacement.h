#pragma once

#include <QComboBox>
#include <QDialog>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QScreen>
#include <QWindow>

namespace ShortcutDialogPlacement {

inline int exec(QDialog& dialog)
{
    class FitOnShow final : public QObject {
    public:
        explicit FitOnShow(QDialog& dialog) : m_dialog(dialog) { dialog.installEventFilter(this); }
    private:
        bool eventFilter(QObject*, QEvent* event) override
        {
            if (event->type() != QEvent::Show)
                return false;
            m_dialog.removeEventFilter(this);
            fit();
            return false;
        }

        void fit()
        {
            auto const* const owner = m_dialog.parentWidget();
            auto const* const display = owner ? owner->screen() : m_dialog.screen();
            if (!display)
                return;
            QRect const work = display->availableGeometry();
            QSize const preferred = m_dialog.size();
            if (work.isEmpty() || preferred == preferred.boundedTo(work.size()))
                return;
            auto const* const handle = m_dialog.windowHandle();
            QSize const room = work.marginsRemoved(handle ? handle->frameMargins() : QMargins()).size();
            if (room.isEmpty())
                return;

            auto* const layout = qobject_cast<QBoxLayout*>(m_dialog.layout());
            auto* const sets = m_dialog.findChild<QComboBox*>(QStringLiteral("ShortcutSets"), Qt::FindDirectChildrenOnly);
            auto* const first = layout ? layout->itemAt(0) : nullptr;
            auto* const setRow = first ? qobject_cast<QHBoxLayout*>(first->layout()) : nullptr;
            if (setRow && sets && setRow->indexOf(sets) == 1) {
                QMargins const margins = layout->contentsMargins();
                if (setRow->minimumSize().width() > room.width() - margins.left() - margins.right()) {
                    if (auto* const label = qobject_cast<QLabel*>(setRow->itemAt(0)->widget())) {
                        auto* const selector = new QHBoxLayout;
                        setRow->removeWidget(label);
                        setRow->removeWidget(sets);
                        selector->addWidget(label);
                        selector->addWidget(sets, 1);
                        layout->insertLayout(0, selector);
                        setRow->insertStretch(0, 1);
                    }
                }
            }
            if (layout)
                layout->activate();
            m_dialog.resize(preferred.boundedTo(room));
        }

        QDialog& m_dialog;
    } fit(dialog);

    return dialog.exec();
}

}
