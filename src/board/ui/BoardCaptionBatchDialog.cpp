#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>

QString BoardWindow::captionBatchEditBlock() const
{
    if (m_playback->playing())
        return tr("Stop playback before replacing captions.");
    if (m_stage->canvas()->textEntryActive())
        return tr("Use Go to Stage to finish or cancel the text before replacing captions.");
    if (m_stage->canvas()->planeInputActive())
        return tr("Finish or cancel the drawing gesture before replacing captions.");
    if (m_captions->hasUncommittedPanelEdit() || m_captions->panelFieldHasFocus())
        return tr("Finish or cancel the panel name or duration edit in Inspector first.");
    if (m_captions->hasCaptionPreedit())
        return tr("Finish or cancel text composition in the caption field first.");
    return {};
}

void BoardWindow::showCaptionReplacePreview(QPushButton& source, QLabel& finderStatus, QString const& find,
                                            QString const& replacement, Qt::CaseSensitivity sensitivity)
{
    if (QApplication::activeModalWidget() || !source.isVisible() || source.visibleRegion().isEmpty())
        return;
    if (QString const issue = captionBatchEditBlock(); !issue.isEmpty()) {
        finderStatus.setText(issue);
        return;
    }
    auto const preview = std::make_shared<BoardDocument::CaptionReplacePreview const>(
        m_document.previewCaptionReplacements(find, replacement, sensitivity));
    if (!preview->issue().isEmpty()) {
        finderStatus.setText(preview->issue());
        return;
    }
    if (preview->rows().isEmpty()) {
        finderStatus.setText(tr("No caption fields would change."));
        return;
    }

    auto* const finder = source.window();
    auto* const dialog = new QDialog(finder);
    dialog->setObjectName(QStringLiteral("BoardCaptionReplacePreview"));
    dialog->setWindowTitle(tr("Replace Selected Captions"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowModality(Qt::ApplicationModal);
    auto* const layout = new QVBoxLayout(dialog);
    auto* const choices = new QLabel(tr("Check the caption fields to change. Highlight a row to see the full Before and After text."), dialog);
    choices->setTextFormat(Qt::PlainText);
    choices->setWordWrap(true);
    layout->addWidget(choices);

    auto* const rows = new QListWidget(dialog);
    rows->setObjectName(QStringLiteral("BoardCaptionReplaceRows"));
    rows->setAccessibleName(tr("Caption fields with proposed replacements"));
    rows->setAccessibleDescription(tr("Use Space to check a field. Highlighting a row does not check it or move the storyboard."));
    rows->setUniformItemSizes(true);
    rows->setTextElideMode(Qt::ElideRight);
    rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows->setMinimumHeight(66);
    for (auto const& row : preview->rows()) {
        QString const text = tr("Scene %1, Panel %2 · %n change(s) · %3", nullptr, row.replacements)
                                 .arg(row.shot + 1).arg(row.panel + 1).arg(row.field);
        auto* item = new QListWidgetItem(text, rows);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        item->setToolTip(QStringLiteral("<qt>%1</qt>").arg(text.toHtmlEscaped()));
        item->setData(Qt::AccessibleDescriptionRole, text);
    }
    layout->addWidget(rows, 3);

    auto* const details = new QHBoxLayout;
    auto addText = [dialog, details](QString const& heading, char const* name) {
        auto* const column = new QVBoxLayout;
        auto* const label = new QLabel(heading, dialog);
        auto* const text = new QPlainTextEdit(dialog);
        text->setObjectName(QLatin1String(name));
        text->setAccessibleName(heading);
        text->setReadOnly(true);
        text->setTabChangesFocus(true);
        text->setMinimumSize(0, 56);
        text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        label->setBuddy(text);
        column->addWidget(label);
        column->addWidget(text);
        details->addLayout(column, 1);
        return text;
    };
    auto* const before = addText(tr("Before"), "BoardCaptionReplaceBefore");
    auto* const after = addText(tr("After"), "BoardCaptionReplaceAfter");
    layout->addLayout(details, 2);

    auto* const summary = new QLabel(dialog);
    summary->setObjectName(QStringLiteral("BoardCaptionReplaceSummary"));
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* const apply = buttons->addButton(tr("Apply Checked"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("BoardCaptionReplaceApply"));
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);

    auto const checked = [rows] {
        QVector<int> selected;
        for (int i = 0; i < rows->count(); ++i)
            if (rows->item(i)->checkState() == Qt::Checked)
                selected.push_back(i);
        return selected;
    };
    auto const update = [this, preview, summary, apply, checked] {
        auto const selected = checked();
        QString issue;
        if (!m_document.captionReplacePreviewCurrent(*preview))
            issue = tr("The storyboard changed. Close this preview and open it again.");
        else
            issue = captionBatchEditBlock();
        apply->setEnabled(issue.isEmpty() && !selected.isEmpty());
        if (!issue.isEmpty()) {
            summary->setText(issue);
            return;
        }
        int count = 0;
        for (int const index : selected)
            count += preview->rows()[index].replacements;
        summary->setText(tr("%1 checked of %2 caption fields · %n replacement(s)", nullptr, count)
                             .arg(selected.size()).arg(preview->rows().size()));
    };
    connect(rows, &QListWidget::currentRowChanged, dialog, [rows, before, after, preview](int index) {
        if (index < 0 || index >= rows->count())
            return;
        auto const& row = preview->rows()[index];
        before->setPlainText(row.before);
        after->setPlainText(row.after);
        after->setPlaceholderText(row.after.isEmpty() ? BoardWindow::tr("Empty caption") : QString());
    });
    connect(rows, &QListWidget::itemChanged, dialog, update);
    connect(m_document.undoStack(), &QUndoStack::indexChanged, dialog, update);
    connect(&m_document, &BoardDocument::projectChanged, dialog, update);
    connect(m_playback, &BoardPlayback::playingChanged, dialog, update);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(apply, &QPushButton::clicked, dialog, [this, dialog, preview, summary, checked, report = QPointer<QLabel>(&finderStatus)] {
        if (QString const issue = captionBatchEditBlock(); !issue.isEmpty()) {
            summary->setText(issue);
            return;
        }
        auto const selected = checked();
        QString error;
        if (!m_document.applyCaptionReplacements(*preview, selected, &error)) {
            summary->setText(error);
            return;
        }
        if (report)
            report->setText(tr("Updated %n checked caption field(s).", nullptr, int(selected.size())));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, finder, [origin = QPointer<QPushButton>(&source)] {
        if (!origin || !origin->isVisible() || !origin->isEnabled())
            return;
        origin->window()->activateWindow();
        origin->setFocus(Qt::OtherFocusReason);
    });
    rows->setCurrentRow(0);
    update();
    QRect const area = source.screen()->availableGeometry().adjusted(12, 22, -12, -12);
    dialog->resize(std::min(660, area.width()), std::min(500, area.height()));
    dialog->move(area.center() - QPoint(dialog->width() / 2, dialog->height() / 2));
    dialog->show();
    rows->setFocus(Qt::OtherFocusReason);
}
