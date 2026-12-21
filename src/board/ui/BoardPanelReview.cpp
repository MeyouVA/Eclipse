// Eclipse - filter, mark and visit exact Storyboard review panels.
#include "board/ui/BoardWindow.h"

#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardReviewExchangeDialog.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QListView>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <optional>

namespace {
using Status = BoardPanel::ReviewStatus;
constexpr std::array choices{Status::NotMarked, Status::NeedsRevision, Status::ReadyForReview, Status::Approved};

QString statusName(Status status)
{
    switch (status) {
    case Status::NotMarked: return BoardWindow::tr("Not marked");
    case Status::NeedsRevision: return BoardWindow::tr("Needs revision");
    case Status::ReadyForReview: return BoardWindow::tr("Ready for review");
    case Status::Approved: return BoardWindow::tr("Approved");
    }
    return BoardWindow::tr("Not marked");
}

QString position(int scene, int panel)
{
    return BoardWindow::tr("Scene %1, Panel %2").arg(scene + 1).arg(panel + 1);
}

QLabel* plain(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

class PanelReviewList final : public QAbstractListModel {
public:
    struct Row {
        int scene;
        int panel;
        Status status;
        QString sceneName;
        QString panelName;
    };

    PanelReviewList(BoardProject const& project, QObject* parent) : QAbstractListModel(parent)
    {
        for (int s = 0; s < project.shots.size(); ++s) {
            auto const& scene = project.shots[s];
            for (int p = 0; p < scene.panels.size(); ++p) {
                auto const& panel = scene.panels[p];
                m_rows.append({s, p, panel.reviewStatus, scene.name, panel.name});
            }
        }
        setFilter(std::nullopt);
    }

    int rowCount(QModelIndex const& parent = {}) const override
    {
        return parent.isValid() ? 0 : int(m_visible.size());
    }

    QVariant data(QModelIndex const& index, int role) const override
    {
        int const from = sourceIndex(index);
        if (from < 0)
            return {};
        auto const& row = m_rows[from];
        if (role != Qt::DisplayRole && role != Qt::AccessibleTextRole && role != Qt::ToolTipRole)
            return {};
        QString names = row.sceneName;
        if (!row.panelName.trimmed().isEmpty())
            names = BoardWindow::tr("%1 / %2").arg(row.sceneName, row.panelName);
        QString const text = BoardWindow::tr("%1  |  %2  |  %3")
            .arg(position(row.scene, row.panel), statusName(row.status), names);
        return role == Qt::ToolTipRole
            ? QStringLiteral("<qt><span>%1</span></qt>").arg(text.toHtmlEscaped()) : text;
    }

    int sourceIndex(QModelIndex const& index) const
    {
        return index.model() == this && index.row() >= 0 && index.row() < m_visible.size()
            ? m_visible[index.row()] : -1;
    }

    Row const* at(int source) const
    {
        return source >= 0 && source < m_rows.size() ? &m_rows[source] : nullptr;
    }

    QModelIndex visibleIndex(int source) const
    {
        auto const at = std::lower_bound(m_visible.cbegin(), m_visible.cend(), source);
        return at != m_visible.cend() && *at == source ? index(int(at - m_visible.cbegin()), 0) : QModelIndex{};
    }

    int size() const { return int(m_rows.size()); }

    void setFilter(std::optional<Status> status)
    {
        beginResetModel();
        m_filter = status;
        m_visible.clear();
        for (int i = 0; i < m_rows.size(); ++i)
            if (!m_filter || m_rows[i].status == *m_filter)
                m_visible.append(i);
        endResetModel();
    }

    bool mark(int source, Status status)
    {
        m_rows[source].status = status;
        if (m_filter && *m_filter != status) {
            setFilter(m_filter);
            return false;
        }
        QModelIndex const changed = visibleIndex(source);
        emit dataChanged(changed, changed, {Qt::DisplayRole, Qt::AccessibleTextRole, Qt::ToolTipRole});
        return true;
    }

private:
    QVector<Row> m_rows;
    QVector<int> m_visible;
    std::optional<Status> m_filter;
};
}

void BoardWindow::showPanelReview(QWidget* source)
{
    if (!source || source->visibleRegion().isEmpty() || QApplication::activeModalWidget() || m_document.path().isEmpty())
        return;
    auto const editBlock = [this]() -> QString {
        if (m_stage->canvas()->textEntryActive())
            return tr("Use Go to Stage to finish or cancel the text before changing review marks or panels.");
        if (m_captions->hasUncommittedPanelEdit())
            return tr("Finish or cancel the pending panel name or duration in Inspector first.");
        if (m_captions->panelFieldHasFocus())
            return tr("Leave the panel name or duration editor before opening Panel Review.");
        auto const* caption = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
        if (caption && m_captions->isAncestorOf(caption))
            return tr("Leave the caption field first so unfinished input stays in its editor.");
        if (m_stage->canvas()->planeInputActive())
            return tr("Finish or cancel the drawing gesture before opening Panel Review.");
        return {};
    };
    if (QString const blocked = editBlock(); !blocked.isEmpty()) {
        statusBar()->showMessage(blocked, 5500);
        QToolTip::showText(source->mapToGlobal(QPoint(0, source->height())), blocked, source);
        return;
    }

    QString const path = m_document.path(), pack = m_document.packPath();
    QDialog dialog(source->window());
    dialog.setObjectName(QStringLiteral("BoardPanelReviewDialog"));
    dialog.setWindowTitle(tr("Panel Review"));
    auto* const layout = new QVBoxLayout(&dialog);
    layout->addWidget(plain(tr("Review marks are assigned by hand. They do not verify that the current artwork has been checked."), &dialog));

    auto* const filters = new QFormLayout;
    auto* const filter = new QComboBox(&dialog);
    filter->setObjectName(QStringLiteral("BoardPanelReviewFilter"));
    filter->setAccessibleName(tr("Filter panels by review status"));
    filter->addItem(tr("All statuses"));
    for (auto status : choices)
        filter->addItem(statusName(status));
    filters->addRow(tr("Show:"), filter);
    layout->addLayout(filters);

    auto* const model = new PanelReviewList(m_document.project(), &dialog);
    auto* const panels = new QListView(&dialog);
    panels->setObjectName(QStringLiteral("BoardPanelReviewList"));
    panels->setAccessibleName(tr("Panels in scene order with their current review marks"));
    panels->setAccessibleDescription(tr("Select a row by scene and panel number. Browsing does not change the storyboard selection."));
    panels->setModel(model);
    panels->setUniformItemSizes(true);
    panels->setTextElideMode(Qt::ElideRight);
    panels->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panels->setMinimumSize(0, 68);
    layout->addWidget(panels, 1);

    auto* const edits = new QFormLayout;
    auto* const mark = new QComboBox(&dialog);
    mark->setObjectName(QStringLiteral("BoardPanelReviewMark"));
    mark->setAccessibleName(tr("New status for the selected panel"));
    for (auto status : choices)
        mark->addItem(statusName(status));
    edits->addRow(tr("Mark selected panel:"), mark);
    layout->addLayout(edits);

    auto* const summary = plain({}, &dialog);
    summary->setObjectName(QStringLiteral("BoardPanelReviewSummary"));
    layout->addWidget(summary);
    auto* const feedback = plain({}, &dialog);
    feedback->setObjectName(QStringLiteral("BoardPanelReviewFeedback"));
    layout->addWidget(feedback);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Status"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("BoardPanelReviewApply"));
    auto* const go = buttons->addButton(tr("Go to Panel"), QDialogButtonBox::ActionRole);
    go->setObjectName(QStringLiteral("BoardPanelReviewGo"));
    go->setToolTip(tr("Go to the first frame of the selected panel without setting its status."));
    for (auto* button : {apply, go, buttons->button(QDialogButtonBox::Close)})
        button->setAutoDefault(false);
    auto* const exchange = new QToolButton(&dialog);
    auto* const footer = new QHBoxLayout;
    footer->addWidget(exchange);
    footer->addStretch();
    footer->addWidget(buttons);
    layout->addLayout(footer);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool invalidated = false;
    bool applying = false;
    QString message;
    QPair<int, int> destination{-1, -1};
    auto selection = panels->selectionModel();
    auto const chosen = [&]() {
        QModelIndex const row = panels->currentIndex();
        return !invalidated && selection->isSelected(row) ? model->sourceIndex(row) : -1;
    };
    auto const bound = [&] { return !invalidated && m_document.path() == path && m_document.packPath() == pack; };
    auto const unavailable = [&] {
        if (!bound())
            return tr("The storyboard changed. Close and reopen Panel Review.");
        if (m_playback->playing())
            return tr("Pause playback before applying a mark or going to another panel. You can still browse.");
        return editBlock();
    };
    auto const readMark = [&]() -> std::optional<Status> {
        int const index = mark->currentIndex();
        if (index < 0 || index >= int(choices.size()))
            return std::nullopt;
        return choices[size_t(index)];
    };
    auto const currentRow = [&](PanelReviewList::Row const* row) {
        auto const* target = row ? m_document.panel(row->scene, row->panel) : nullptr;
        return target && target->reviewStatus == row->status;
    };
    auto const update = [&] {
        auto const* row = model->at(chosen());
        auto const wanted = readMark();
        QString const blocked = unavailable();
        bool const live = bound() && currentRow(row);
        mark->setEnabled(live);
        bool const isHere = live && m_selected == qMakePair(row->scene, row->panel);
        apply->setEnabled(live && blocked.isEmpty() && wanted && *wanted != row->status);
        go->setEnabled(live && blocked.isEmpty() && !isHere);
        summary->setText(tr("Showing %1 of %2 panels.").arg(model->rowCount()).arg(model->size()));
        if (!blocked.isEmpty())
            feedback->setText(blocked);
        else if (!message.isEmpty())
            feedback->setText(message);
        else if (!row)
            feedback->setText(model->rowCount() == 0 ? tr("No panels match. Choose All statuses to show the whole storyboard.")
                                                     : tr("Select a panel to mark it or go to its first frame."));
        else
            feedback->setText(isHere ? tr("%1 is already the current panel.").arg(position(row->scene, row->panel))
                                     : tr("Selected: %1.").arg(position(row->scene, row->panel)));
    };
    auto const updateMark = [&] {
        QSignalBlocker const pause(mark);
        if (auto const* row = model->at(chosen()))
            mark->setCurrentIndex(int(row->status));
        else
            mark->setCurrentIndex(-1);
    };
    auto const invalidate = [&] {
        invalidated = true;
        filter->setEnabled(false);
        panels->setEnabled(false);
        update();
    };
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(&m_document, &BoardDocument::panelReviewStatusChanged, &dialog, [&] {
        if (!applying)
            invalidate();
    });
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, update);
    connect(selection, &QItemSelectionModel::selectionChanged, &dialog, [&] {
        message.clear();
        updateMark();
        update();
    });
    connect(filter, &QComboBox::currentIndexChanged, &dialog, [&] {
        int const previous = chosen();
        int const index = filter->currentIndex() - 1;
        model->setFilter(index >= 0 && index < int(choices.size()) ? std::optional<Status>(choices[size_t(index)]) : std::nullopt);
        QModelIndex const exact = model->visibleIndex(previous);
        selection->setCurrentIndex(exact, QItemSelectionModel::ClearAndSelect);
        message.clear();
        updateMark();
        update();
    });
    connect(mark, &QComboBox::currentIndexChanged, &dialog, [&] {
        message.clear();
        update();
    });
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        int const index = chosen();
        auto const* row = model->at(index);
        auto const wanted = readMark();
        if (!unavailable().isEmpty() || !currentRow(row) || !wanted || *wanted == row->status) {
            update();
            return;
        }
        QString const target = position(row->scene, row->panel);
        QScopedValueRollback const ownEdit(applying, true);
        if (!m_document.setPanelReviewStatus(row->scene, row->panel, row->status, *wanted) || invalidated) {
            update();
            return;
        }
        bool const remains = model->mark(index, *wanted);
        if (!remains) {
            selection->setCurrentIndex({}, QItemSelectionModel::Clear);
            message = tr("%1 was updated and is outside this filter. Choose All statuses to see it.").arg(target);
        } else
            message = tr("%1 marked %2. Save to keep this change.").arg(target, statusName(*wanted));
        updateMark();
        update();
    });
    connect(go, &QPushButton::clicked, &dialog, [&] {
        auto const* row = model->at(chosen());
        if (!unavailable().isEmpty() || !currentRow(row) || m_selected == qMakePair(row->scene, row->panel)) {
            update();
            return;
        }
        destination = {row->scene, row->panel};
        dialog.accept();
    });

    QString exchangeCompleted;
    BoardReviewExchangeDialog::attach(*exchange, dialog, m_document, unavailable, statusName, [&](QString const& text, bool closeReview) {
        if (closeReview) {
            exchangeCompleted = text;
            dialog.reject();
        } else {
            message = text;
            update();
        }
    });
    updateMark();
    update();
    dialog.resize(QSize(550, 430).boundedTo(source->screen()->availableGeometry().size() - QSize(24, 32)));
    filter->setFocus();
    int const result = dialog.exec();
    if (!exchangeCompleted.isEmpty())
        statusBar()->showMessage(exchangeCompleted, 6000);
    if (result == QDialog::Accepted && destination.first >= 0 && destination.second >= 0 && unavailable().isEmpty()
        && m_selected != destination && m_document.panel(destination.first, destination.second))
        selectPanel(destination.first, destination.second);
}
