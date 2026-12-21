// Eclipse - reach scoped picture exports from the non-editing Timeline gutter.
#include "board/ui/BoardWindow.h"

#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"
#include "board/ui/export/BoardExport.h"

#include <QApplication>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScopedValueRollback>
#include <QStatusBar>
#include <QToolTip>
#include <QUndoStack>

void BoardWindow::showIllustratedReviewMenu(QWidget* source)
{
    if (!source || source->visibleRegion().isEmpty() || m_exporting || QApplication::activePopupWidget() || QApplication::activeModalWidget())
        return;

    QPointer<QWidget> const owner(source);
    QString const path = m_document.path(), packed = m_document.packPath();
    auto const selected = m_selected;
    int const frame = m_timeline->frame();
    bool changed = false;
    auto const block = [&]() -> QString {
        if (!owner || changed || path.isEmpty() || path != m_document.path() || packed != m_document.packPath()
            || selected != m_selected || frame != m_timeline->frame())
            return tr("The storyboard or selected panel changed. Reopen Review to export the current selection.");
        if (m_playback->playing())
            return tr("Pause playback before exporting from the Timeline Review menu.");
        if (m_stage->canvas()->textEntryActive())
            return tr("Use Go to Stage to finish or cancel the text before exporting from Review.");
        if (m_captions->hasUncommittedPanelEdit() || m_captions->panelFieldHasFocus())
            return tr("Finish or cancel the pending panel name or duration in Inspector before exporting from Review.");
        auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
        if (caption && m_captions->isAncestorOf(caption))
            return tr("Leave the caption field before opening the Review export menu.");
        if (m_stage->canvas()->planeInputActive())
            return tr("Finish or cancel the drawing gesture before exporting from Review.");
        return {};
    };
    if (QString const reason = block(); !reason.isEmpty()) {
        statusBar()->showMessage(reason, 6000);
        if (source->window() != this)
            QToolTip::showText(source->mapToGlobal(QPoint(0, source->height())), reason, source);
        return;
    }

    QMenu menu(source);
    menu.setObjectName(QStringLiteral("BoardIllustratedReviewMenu"));
    auto* const review = menu.addAction(tr("Export Review Sheet..."));
    review->setObjectName(QStringLiteral("BoardIllustratedReviewExport"));
    auto* const pictures = menu.addAction(tr("Export Picture Range..."));
    pictures->setObjectName(QStringLiteral("BoardPictureRangeExport"));
    auto* const editable = menu.addAction(tr("Prepare Editable &Cut Copy..."));
    editable->setObjectName(QStringLiteral("BoardEditableCutCopy"));
    auto const invalidate = [&] { changed = true; menu.close(); };
    connect(&m_document, &BoardDocument::projectAboutToReset, &menu, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &menu, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &menu, [&](int at) { if (at != frame) invalidate(); });
    auto* const chosen = menu.exec(source->mapToGlobal(QPoint(0, source->height())));
    if ((chosen != review && chosen != pictures && chosen != editable) || !owner || !block().isEmpty())
        return;
    QScopedValueRollback<bool> const exporting(m_exporting, true);
    if (chosen == pictures) {
        QScopedValueRollback<bool> const packedPictures(m_exportingPackedPictures, !packed.isEmpty());
        BoardExport::pictureRange(*this, *owner->window(), m_document, selected.first, selected.second, block);
    } else if (chosen == editable) {
        QScopedValueRollback<bool> const preparing(m_preparingEditableCut, true);
        connect(m_document.undoStack(), &QUndoStack::indexChanged, &menu, invalidate);
        connect(m_playback, &BoardPlayback::playingChanged, &menu, [&](bool playing) { if (playing) invalidate(); });
        BoardExport::editableCut(*this, *owner->window(), m_document, selected.first, selected.second, block);
    } else {
        BoardExport::reviewSheet(*this, m_document, selected.first, selected.second, block, owner->window());
    }
}
