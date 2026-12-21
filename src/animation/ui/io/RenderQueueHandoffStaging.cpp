// Eclipse - a Batch Rendering window's separate, non-runnable handoff staging shelf.
#include "animation/ui/io/RenderQueueHandoff.h"

#include "animation/ui/io/RenderQueue.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSplitter>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

namespace render_queue {
namespace {

QString tr(char const* text) { return QCoreApplication::translate("RenderQueueHandoffStaging", text); }

QString boardRange(StagedShot const& shot) { return tr("%1–%2").arg(shot.boardFirst).arg(shot.boardLast); }
QString localRange(StagedShot const& shot) { return tr("%1–%2").arg(shot.localFirst).arg(shot.localLast); }

}

qsizetype stagedShotCount(HandoffStaging const& staging)
{
    qsizetype count = 0;
    for (auto const& handoff : staging)
        count += handoff.shots.size();
    return count;
}

void showHandoffStaging(RenderQueue& queue, HandoffStaging& staging)
{
    if (staging.isEmpty())
        return;
    QDialog dialog(&queue);
    dialog.setObjectName(QStringLiteral("RenderHandoffStaging"));
    dialog.setWindowTitle(tr("Staged Storyboard Plans"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* caption = new QLabel(tr("Staging keeps reviewed plans in this Batch Rendering window only. No jobs are queued, no output folders are reserved, and nothing can render from here. Source files and destinations can change after staging."), &dialog);
    caption->setObjectName(QStringLiteral("RenderHandoffStagingNotice"));
    caption->setTextFormat(Qt::PlainText);
    caption->setWordWrap(true);
    layout->addWidget(caption);

    auto* split = new QSplitter(Qt::Vertical, &dialog);
    split->setChildrenCollapsible(false);
    auto* table = new QTableWidget(int(stagedShotCount(staging)), 4, split);
    table->setObjectName(QStringLiteral("RenderHandoffStagingTable"));
    table->setAccessibleName(tr("Staged Storyboard scenes, not queued to render"));
    table->setHorizontalHeaderLabels({tr("Scene"), tr("Storyboard frames"), tr("Local frames"), tr("Handoff folder")});
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setTabKeyNavigation(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setTextElideMode(Qt::ElideMiddle);
    table->verticalHeader()->hide();
    auto* header = table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(3, QHeaderView::Stretch);

    QStringList fullDetails;
    for (auto const& handoff : staging)
        for (auto const& shot : handoff.shots) {
            int const row = int(fullDetails.size());
            table->setItem(row, 0, new QTableWidgetItem(QString::number(shot.ordinal)));
            table->setItem(row, 1, new QTableWidgetItem(boardRange(shot)));
            table->setItem(row, 2, new QTableWidgetItem(localRange(shot)));
            table->setItem(row, 3, new QTableWidgetItem(QFileInfo(handoff.sourceRoot).fileName()));
            fullDetails << QStringList{
                tr("Storyboard scene %1: frames %2").arg(QString::number(shot.ordinal), boardRange(shot)),
                tr("Local frames: %1").arg(localRange(shot)),
                tr("Source handoff: %1").arg(QDir::toNativeSeparators(handoff.sourceRoot)),
                tr("Saved scene: %1").arg(QDir::toNativeSeparators(shot.scene)),
                tr("Proposed output folder: %1").arg(QDir::toNativeSeparators(shot.folder)),
                tr("First PNG: %1").arg(shot.firstImage),
                tr("Last PNG: %1").arg(shot.lastImage)}.join(u'\n');
        }
    auto* detail = new QPlainTextEdit(split);
    detail->setObjectName(QStringLiteral("RenderHandoffStagingDetails"));
    detail->setAccessibleName(tr("Selected staged scene and proposed output"));
    detail->setReadOnly(true);
    detail->setTabChangesFocus(true);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    layout->addWidget(split, 1);
    QObject::connect(table, &QTableWidget::currentCellChanged, detail,
                     [detail, fullDetails](int row) { detail->setPlainText(fullDetails.value(row)); });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* clear = buttons->addButton(tr("Clear All Staged Plans"), QDialogButtonBox::ResetRole);
    clear->setObjectName(QStringLiteral("RenderHandoffStagingClear"));
    clear->setAutoDefault(false);
    QObject::connect(clear, &QPushButton::clicked, &dialog, [&] {
        staging.clear();
        dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    QSize const available = queue.screen()->availableGeometry().size();
    dialog.resize(QSize(720, 460).boundedTo(available - QSize(24, 36)));
    table->setCurrentCell(0, 0);
    table->setFocus();
    dialog.exec();
}

}
