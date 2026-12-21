// Eclipse - native Batch Rendering review; there is deliberately no Render or Apply button here.
#include "animation/ui/io/RenderQueueReview.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace render_queue {
namespace {

QString tr(char const* text, char const* comment = nullptr, int n = -1)
{
    return QCoreApplication::translate("RenderQueueReview", text, comment, n);
}

QString spanText(Span const& span) { return tr("%1–%2").arg(span.first).arg(span.last); }

QString sizeText(QSize const& size) { return tr("%1 × %2").arg(size.width()).arg(size.height()); }

QString details(ReviewRow const& row, RenderQueue::Job const& job)
{
    QStringList lines{tr("Queue row %1 • Priority %2").arg(row.queueRow).arg(job.priority),
                      tr("Saved scene: %1").arg(QDir::toNativeSeparators(row.scene)),
                      tr("Output folder: %1").arg(QDir::toNativeSeparators(row.folder)),
                      tr("Image suffix: %1").arg(row.suffix)};
    if (row.runNumber > 0) {
        lines << (job.last > 0 ? tr("Requested local frames: %1–%2").arg(job.first).arg(job.last)
                              : tr("Requested local frames: %1 to scene end").arg(job.first));
        if (row.sceneFrames > 0) {
            lines << tr("Saved scene: %1 frames at %2 fps").arg(row.sceneFrames).arg(row.fps, 0, 'g', 8)
                  << tr("Effective local frames: %1 (%n image(s))", nullptr, row.span.last - row.span.first + 1).arg(spanText(row.span))
                  << tr("Output size: %1 pixels").arg(sizeText(row.size))
                  << tr("First output name: %1").arg(row.firstFile)
                  << tr("Last output name: %1").arg(row.lastFile);
        }
    }
    lines << row.notes;
    if (!row.issues.isEmpty())
        lines << QString() << tr("Check before rendering:") << row.issues;
    return lines.join(u'\n');
}

}

void showReview(QWidget* parent, QVector<RenderQueue::Job> jobs)
{
    showReviewDialog(parent, jobs, inspectQueue(jobs));
}

void showReviewDialog(QWidget* parent, QVector<RenderQueue::Job> const& jobs, Review const& review,
                      QString const& title, QString const& introduction, ReviewStagingAction const& stage)
{
    bool const proposed = !introduction.isEmpty();
    QDialog dialog(parent);
    dialog.setObjectName(proposed ? QStringLiteral("RenderHandoffPlan") : QStringLiteral("RenderQueueReview"));
    dialog.setWindowTitle(proposed ? title : tr("Review Render Queue"));
    auto* layout = new QVBoxLayout(&dialog);
    QString caption;
    if (proposed)
        caption = introduction + u'\n';
    caption += tr("Read-only snapshot of the jobs below. Frame numbers start at 1 in each saved scene, not at the Timeline display number.");
    caption += u'\n' + tr("Drawings, media, permissions and render success are not checked. Files can change after review.");
    if (review.omitted)
        caption += u'\n' + tr("%n later queue row(s) not checked.", nullptr, int(review.omitted));
    if (review.rows.isEmpty())
        caption += u'\n' + tr("There are no jobs in this queue.");
    auto* notice = new QLabel(caption, &dialog);
    notice->setTextFormat(Qt::PlainText);
    notice->setWordWrap(true);
    notice->setObjectName(QStringLiteral("RenderQueueReviewNotice"));
    layout->addWidget(notice);
    auto* split = new QSplitter(Qt::Vertical, &dialog);
    split->setChildrenCollapsible(false);
    QStringList columns{tr("Run order"), tr("Saved scene"), tr("Local frames"), tr("Image size"), tr("Review")};
    if (proposed)
        columns.insert(2, tr("Storyboard frames"));
    auto* table = new QTableWidget(int(review.rows.size()), int(columns.size()), split);
    table->setObjectName(QStringLiteral("RenderQueueReviewTable"));
    table->setAccessibleName(proposed ? tr("Proposed jobs in Storyboard order") : tr("Queued jobs in planned render order"));
    table->setHorizontalHeaderLabels(columns);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setTextElideMode(Qt::ElideMiddle);
    table->verticalHeader()->hide();
    auto* head = table->horizontalHeader();
    head->setSectionResizeMode(QHeaderView::ResizeToContents);
    head->setSectionResizeMode(1, QHeaderView::Stretch);
    auto* detail = new QPlainTextEdit(split);
    detail->setObjectName(QStringLiteral("RenderQueueReviewDetails"));
    detail->setAccessibleName(tr("Selected render job details"));
    detail->setReadOnly(true);
    detail->setTabChangesFocus(true);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    layout->addWidget(split, 1);
    for (int i = 0; i < int(review.rows.size()); ++i) {
        ReviewRow const& row = review.rows[i];
        QString const state = !row.runNumber ? tr("Skipped") : row.issues.isEmpty() ? tr("No issue found") : tr("Check details");
        QStringList values{row.runNumber ? QString::number(row.runNumber) : tr("Skipped"),
                           QFileInfo(row.scene).fileName(), row.sceneFrames ? spanText(row.span) : QString(),
                           row.sceneFrames ? sizeText(row.size) : QString(), state};
        if (proposed)
            values.insert(2, row.sourceRange);
        for (int c = 0; c < values.size(); ++c)
            table->setItem(i, c, new QTableWidgetItem(values[c]));
    }
    QObject::connect(table, &QTableWidget::currentCellChanged, &dialog, [&](int current) {
        if (current < 0)
            detail->clear();
        else {
            ReviewRow const& row = review.rows[current];
            detail->setPlainText(details(row, jobs[row.queueRow - 1]));
        }
    });
    if (stage.addAll) {
        auto* row = new QHBoxLayout;
        auto* explain = new QLabel(stage.unavailable.isEmpty()
            ? tr("Keep all these proposals in this window's staging only. This will not render or reserve outputs.")
            : stage.unavailable, &dialog);
        explain->setObjectName(QStringLiteral("RenderHandoffStageExplanation"));
        explain->setTextFormat(Qt::PlainText);
        explain->setWordWrap(true);
        auto* add = new QPushButton(tr("Add All to &Staging"), &dialog);
        add->setObjectName(QStringLiteral("RenderHandoffStageAll"));
        add->setAutoDefault(false);
        add->setEnabled(stage.unavailable.isEmpty());
        row->addWidget(explain, 1);
        row->addWidget(add);
        layout->addLayout(row);
        QObject::connect(add, &QPushButton::clicked, &dialog, [&dialog, &stage, add, explain] {
            QString const issue = stage.addAll();
            if (issue.isEmpty()) {
                dialog.accept();
            } else {
                add->setEnabled(false);
                explain->setText(tr("No scenes were staged. %1").arg(issue));
            }
        });
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    QSize const available = parent->screen()->availableGeometry().size();
    dialog.resize(std::min(760, available.width() - 24), std::min(490, available.height() - 36));
    if (table->rowCount()) {
        table->setCurrentCell(0, 0);
        table->setFocus();
    }
    dialog.exec();
}

}
