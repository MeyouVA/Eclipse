// Eclipse - filter, mark and visit exact Storyboard review panels.
#include "board/ui/BoardWindow.h"

#include "board/model/BoardReviewNote.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardReviewCuesDialog.h"
#include "board/ui/BoardReviewExchangeDialog.h"
#include "board/ui/BoardReviewPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QListView>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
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
        bool hasNote;
        int cueCount;
    };

    PanelReviewList(BoardProject const& project, QObject* parent) : QAbstractListModel(parent)
    {
        for (int s = 0; s < project.shots.size(); ++s) {
            auto const& scene = project.shots[s];
            for (int p = 0; p < scene.panels.size(); ++p) {
                auto const& panel = scene.panels[p];
                m_rows.append({s, p, panel.reviewStatus, scene.name, panel.name, !panel.reviewNote.isEmpty(), int(panel.reviewCues.size())});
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
        QString mark = row.hasNote ? BoardWindow::tr("%1, has review note").arg(statusName(row.status)) : statusName(row.status);
        if (row.cueCount > 0)
            mark += BoardWindow::tr(", %n frame cue(s)", nullptr, row.cueCount);
        QString const text = BoardWindow::tr("%1  |  %2  |  %3")
            .arg(position(row.scene, row.panel), mark, names);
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

    void setFilter(std::optional<Status> status, bool notesOnly = false)
    {
        beginResetModel();
        m_filter = status;
        m_notesOnly = notesOnly;
        m_visible.clear();
        for (int i = 0; i < m_rows.size(); ++i)
            if ((!m_filter || m_rows[i].status == *m_filter) && (!m_notesOnly || m_rows[i].hasNote))
                m_visible.append(i);
        endResetModel();
    }

    bool mark(int source, Status status)
    {
        m_rows[source].status = status;
        if (m_filter && *m_filter != status) {
            setFilter(m_filter, m_notesOnly);
            return false;
        }
        notify(source);
        return true;
    }

    bool note(int source, bool present)
    {
        m_rows[source].hasNote = present;
        if (m_notesOnly && !present) {
            setFilter(m_filter, m_notesOnly);
            return false;
        }
        notify(source);
        return true;
    }

    void cues(int source, int count)
    {
        m_rows[source].cueCount = count;
        notify(source);
    }

private:
    void notify(int source)
    {
        QModelIndex const changed = visibleIndex(source);
        emit dataChanged(changed, changed, {Qt::DisplayRole, Qt::AccessibleTextRole, Qt::ToolTipRole});
    }

    QVector<Row> m_rows;
    QVector<int> m_visible;
    std::optional<Status> m_filter;
    bool m_notesOnly = false;
};
}

void BoardWindow::showPanelReview(QWidget* source)
{
    if (!source || source->visibleRegion().isEmpty() || QApplication::activeModalWidget() || m_document.path().isEmpty())
        return;
    auto const editBlock = [this]() -> QString {
        if (m_stage->canvas()->textEntryActive())
            return tr("Use Go to Stage to finish or cancel the text before changing review marks, notes, or panels.");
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
    QPointer<QWidget> const reviewSource(source), reviewFocus(QApplication::focusWidget());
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
    auto* const noted = new QCheckBox(tr("Has review note"), &dialog);
    noted->setObjectName(QStringLiteral("BoardPanelReviewHasNote"));
    auto* const filterRow = new QHBoxLayout;
    filterRow->addWidget(filter, 1);
    filterRow->addWidget(noted);
    filters->addRow(tr("Show:"), filterRow);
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
    auto* const reviewPlayback = new QPushButton(tr("Review Playback..."), &dialog);
    reviewPlayback->setObjectName(QStringLiteral("BoardPanelReviewPlayback"));
    reviewPlayback->setToolTip(tr("Play checked panels in a separate silent preview. The storyboard playhead does not move."));
    reviewPlayback->setAutoDefault(false);
    auto* const alternateCut = new QPushButton(tr("Alternate Cut..."), &dialog);
    alternateCut->setObjectName(QStringLiteral("BoardPanelReviewAlternateCut"));
    alternateCut->setAccessibleName(tr("Assemble Alternate Cut"));
    alternateCut->setToolTip(tr("Check and reorder exact whole panels in a separate editable picture-only storyboard."));
    alternateCut->setAutoDefault(false);
    auto* const summaryRow = new QHBoxLayout;
    summaryRow->addWidget(summary, 1);
    summaryRow->addWidget(reviewPlayback);
    summaryRow->addWidget(alternateCut);
    layout->addLayout(summaryRow);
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
    auto* const note = new QToolButton(&dialog);
    note->setObjectName(QStringLiteral("BoardPanelReviewNote"));
    note->setText(tr("Review Note..."));
    note->setToolTip(tr("Read or edit a private note on the selected panel. This is not a caption. The note dialog also opens Frame Cues."));
    note->setFocusPolicy(Qt::StrongFocus);
    auto* const footer = new QHBoxLayout;
    footer->addWidget(exchange);
    footer->addWidget(note);
    footer->addStretch();
    footer->addWidget(buttons);
    layout->addLayout(footer);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool invalidated = false;
    bool assembleRequested = false;
    bool applying = false;
    bool applyingNote = false;
    bool applyingCues = false;
    QString message;
    QPair<int, int> destination{-1, -1};
    struct CueVisit {
        BoardReviewCue cue;
        int start;
        int frameBefore;
        QPair<int, int> selectionBefore;
    };
    std::optional<CueVisit> cueVisit;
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
            return tr("Pause playback before applying a mark, editing a note, or going to another panel. You can still browse.");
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
        note->setEnabled(live && blocked.isEmpty());
        reviewPlayback->setEnabled(bound() && blocked.isEmpty() && model->rowCount() > 0);
        alternateCut->setEnabled(bound() && blocked.isEmpty() && model->size() > 0);
        bool const isHere = live && m_selected == qMakePair(row->scene, row->panel);
        apply->setEnabled(live && blocked.isEmpty() && wanted && *wanted != row->status);
        go->setEnabled(live && blocked.isEmpty() && !isHere);
        summary->setText(tr("Showing %1 of %2 panels.").arg(model->rowCount()).arg(model->size()));
        if (!blocked.isEmpty())
            feedback->setText(blocked);
        else if (!message.isEmpty())
            feedback->setText(message);
        else if (!row) {
            QString const empty = noted->isChecked() ? tr("No panels match. Turn off Has review note or choose another status.")
                                                    : tr("No panels match. Choose All statuses to show the whole storyboard.");
            feedback->setText(model->rowCount() == 0 ? empty : tr("Select a panel to mark it or go to its first frame."));
        }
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
        noted->setEnabled(false);
        panels->setEnabled(false);
        update();
    };
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(&m_document, &BoardDocument::panelReviewStatusChanged, &dialog, [&] {
        if (!applying)
            invalidate();
    });
    connect(&m_document, &BoardDocument::panelReviewNoteChanged, &dialog, [&] {
        if (!applyingNote)
            invalidate();
    });
    connect(&m_document, &BoardDocument::panelReviewCuesChanged, &dialog, [&] {
        if (!applyingCues)
            invalidate();
    });
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, update);
    connect(selection, &QItemSelectionModel::selectionChanged, &dialog, [&] {
        message.clear();
        updateMark();
        update();
    });
    auto const applyFilters = [&] {
        int const previous = chosen();
        int const index = filter->currentIndex() - 1;
        model->setFilter(index >= 0 && index < int(choices.size()) ? std::optional<Status>(choices[size_t(index)]) : std::nullopt,
                         noted->isChecked());
        QModelIndex const exact = model->visibleIndex(previous);
        selection->setCurrentIndex(exact, QItemSelectionModel::ClearAndSelect);
        message.clear();
        updateMark();
        update();
    };
    connect(filter, &QComboBox::currentIndexChanged, &dialog, applyFilters);
    connect(noted, &QCheckBox::toggled, &dialog, applyFilters);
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
    connect(note, &QToolButton::clicked, &dialog, [&] {
        int const index = chosen();
        auto const* row = model->at(index);
        if (!unavailable().isEmpty() || !currentRow(row)) {
            update();
            return;
        }

        int const scene = row->scene, panel = row->panel;
        auto const editorSelection = m_selected;
        int const frame = m_timeline->frame();
        QString const before = m_document.panel(scene, panel)->reviewNote;
        QString const target = position(scene, panel);
        auto const ownerProblem = [&]() -> QString {
            QString const blocked = unavailable();
            if (!blocked.isEmpty())
                return blocked;
            auto const* original = m_document.panel(scene, panel);
            if (chosen() != index || !currentRow(model->at(index)) || !original || original->reviewNote != before
                || m_selected != editorSelection || m_timeline->frame() != frame)
                return tr("The selected panel or editor location changed. Close and open the review note again.");
            return {};
        };

        QDialog edit(&dialog);
        edit.setObjectName(QStringLiteral("BoardPanelReviewNoteDialog"));
        edit.setWindowTitle(tr("Private Panel Review Note"));
        auto* const body = new QVBoxLayout(&edit);
        body->addWidget(plain(target, &edit));
        body->addWidget(plain(tr("Saved in this board, not in captions, exports, or Review Exchange. "
                                 "Anyone with a copy of the board can read it."), &edit));
        auto* const text = new QPlainTextEdit(before, &edit);
        text->setObjectName(QStringLiteral("BoardPanelReviewNoteText"));
        text->setAccessibleName(tr("Private review note for %1").arg(target));
        text->setTabChangesFocus(true);
        text->setMinimumHeight(94);
        body->addWidget(text, 1);
        auto* const info = plain({}, &edit);
        info->setObjectName(QStringLiteral("BoardPanelReviewNoteFeedback"));
        body->addWidget(info);
        auto* const actions = new QDialogButtonBox(QDialogButtonBox::Cancel, &edit);
        auto* const cues = actions->addButton(tr("Frame Cues..."), QDialogButtonBox::ActionRole);
        cues->setObjectName(QStringLiteral("BoardPanelReviewCues"));
        cues->setToolTip(tr("Read or add short review text at exact frames of this panel."));
        cues->setAutoDefault(false);
        auto* const submit = actions->addButton(tr("Apply Note"), QDialogButtonBox::ApplyRole);
        submit->setObjectName(QStringLiteral("BoardPanelReviewNoteApply"));
        submit->setAutoDefault(false);
        actions->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
        body->addWidget(actions);

        auto const refresh = [&] {
            QString problem = ownerProblem();
            auto const wanted = problem.isEmpty() ? BoardReviewNote::fromText(text->document()->toRawText(), &problem) : std::nullopt;
            submit->setEnabled(wanted && *wanted != before);
            cues->setEnabled(wanted && *wanted == before);
            if (wanted && *wanted != before)
                info->setText(tr("Apply or cancel this note before opening Frame Cues."));
            else
                info->setText(problem.isEmpty() ? tr("Up to 2,000 characters. Apply a blank note to remove it.") : problem);
        };
        connect(text, &QPlainTextEdit::textChanged, &edit, refresh);
        connect(&m_document, &BoardDocument::projectAboutToReset, &edit, refresh);
        connect(&m_document, &BoardDocument::projectChanged, &edit, refresh);
        connect(&m_document, &BoardDocument::panelReviewStatusChanged, &edit, refresh);
        connect(&m_document, &BoardDocument::panelReviewNoteChanged, &edit, [&] { if (!applyingNote) refresh(); });
        connect(m_playback, &BoardPlayback::playingChanged, &edit, refresh);
        connect(selection, &QItemSelectionModel::selectionChanged, &edit, refresh);
        connect(actions, &QDialogButtonBox::rejected, &edit, &QDialog::reject);
        connect(cues, &QPushButton::clicked, &edit, [&] {
            auto const cueBlock = [&]() -> QString {
                if (QString const why = ownerProblem(); !why.isEmpty())
                    return why;
                auto const* textLayout = text->textCursor().block().layout();
                auto const prose = BoardReviewNote::fromText(text->document()->toRawText());
                if (!prose || *prose != before || (textLayout && !textLayout->preeditAreaText().isEmpty()))
                    return tr("Apply or cancel the pending panel note before opening Frame Cues.");
                return {};
            };
            if (QString const why = cueBlock(); !why.isEmpty()) {
                info->setText(why);
                return;
            }
            auto const* original = m_document.panel(scene, panel);
            int const first = m_timeline->panelStart(scene, panel);
            if (!original || first < 0)
                return;
            auto const* shown = m_timeline->spanAt(frame);
            int const at = shown && shown->shot == scene && shown->panel == panel && shown->start == first
                && frame - first >= 0 && frame - first < original->length ? frame - first + 1 : 0;
            BoardReviewCuesDialog::Panel const targetPanel{scene, panel, first, original->length,
                m_document.project().startFrame, at, target, original->reviewCues};
            auto const result = BoardReviewCuesDialog::show(edit, m_document, *m_playback, targetPanel, cueBlock, applyingCues);
            if (result.visit && cueBlock().isEmpty()) {
                cueVisit = CueVisit{*result.visit, first, frame, editorSelection};
                destination = {scene, panel};
                // Finish the inner editor before dismissing its review owner.
                edit.reject();
                return;
            }
            if (result.applied) {
                if (bound())
                    if (auto const* committed = m_document.panel(scene, panel)) {
                        model->cues(index, int(committed->reviewCues.size()));
                        message = tr("Frame cues updated for %1. Save to keep the change.").arg(target);
                        update();
                    }
                // Applying cues returns to the review row without applying the panel prose.
                edit.reject();
                return;
            }
            if (edit.isVisible()) {
                edit.activateWindow();
                (cues->isEnabled() ? static_cast<QWidget*>(cues) : text)->setFocus(Qt::OtherFocusReason);
            }
        });
        QString accepted;
        connect(submit, &QPushButton::clicked, &edit, [&] {
            QString problem = ownerProblem();
            auto proposal = problem.isEmpty() ? BoardReviewNote::fromText(text->document()->toRawText(), &problem) : std::nullopt;
            if (!proposal || *proposal == before) {
                refresh();
                return;
            }
            QScopedValueRollback const ownEdit(applyingNote, true);
            if (!m_document.setPanelReviewNote(scene, panel, before, *proposal, &problem)) {
                refresh();
                if (!problem.isEmpty())
                    info->setText(problem);
                return;
            }
            accepted = std::move(*proposal);
            edit.accept();
        });

        QRect const area = edit.screen()->availableGeometry().adjusted(12, 12, -12, -16);
        edit.resize(QSize(510, 338).boundedTo(area.size()));
        edit.move(area.center() - QPoint(edit.width() / 2, edit.height() / 2));
        text->setFocus();
        refresh();
        auto const returnFocus = [&] {
            if (!dialog.isVisible())
                return;
            dialog.activateWindow();
            QWidget* const next = note->isEnabled() ? static_cast<QWidget*>(note)
                : filter->isEnabled() ? static_cast<QWidget*>(filter) : buttons->button(QDialogButtonBox::Close);
            next->setFocus(Qt::OtherFocusReason);
        };
        int const noteResult = edit.exec();
        if (cueVisit) {
            if (bound())
                dialog.accept();
            else
                cueVisit.reset();
            return;
        }
        if (noteResult != QDialog::Accepted || !bound()) {
            returnFocus();
            return;
        }
        bool const remains = model->note(index, !accepted.isEmpty());
        if (!remains) {
            selection->setCurrentIndex({}, QItemSelectionModel::Clear);
            message = tr("Note removed from %1, which is no longer shown in this filter. Save to keep the change.").arg(target);
        } else if (accepted.isEmpty())
            message = tr("Note removed from %1. Save to keep the change.").arg(target);
        else
            message = tr("Note applied to %1. Save to keep the change.").arg(target);
        update();
        returnFocus();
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

    connect(reviewPlayback, &QPushButton::clicked, &dialog, [&] {
        if (QApplication::activeModalWidget() != &dialog || !unavailable().isEmpty() || model->rowCount() == 0)
            return;
        QPointer<QWidget> const anchor(source);
        auto const editorSelection = m_selected;
        int const editorFrame = m_timeline->frame();
        board_review_playback::show(dialog, *source, *model, m_document, *m_playback,
            [&](QModelIndex const& index) { return model->sourceIndex(index); },
            [&] {
                return anchor && !anchor->visibleRegion().isEmpty() && dialog.isVisible()
                    && unavailable().isEmpty() && m_selected == editorSelection && m_timeline->frame() == editorFrame;
            });
        if (dialog.isVisible()) {
            dialog.activateWindow();
            QWidget* const next = reviewPlayback->isEnabled() ? reviewPlayback : buttons->button(QDialogButtonBox::Close);
            next->setFocus(Qt::OtherFocusReason);
        }
    });

    connect(alternateCut, &QPushButton::clicked, &dialog, [&] {
        if (QApplication::activeModalWidget() != &dialog || !unavailable().isEmpty())
            return;
        auto const* row = model->at(chosen());
        auto const wanted = readMark();
        if (currentRow(row) && wanted && *wanted != row->status) {
            message = tr("Apply or restore the chosen status before assembling an alternate cut.");
            update();
            return;
        }
        assembleRequested = true;
        dialog.reject();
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
    if (assembleRequested) {
        if (reviewSource && unavailable().isEmpty())
            showAlternateCut(*reviewSource, reviewFocus);
        return;
    }
    if (!exchangeCompleted.isEmpty())
        statusBar()->showMessage(exchangeCompleted, 6000);
    auto const* target = result == QDialog::Accepted && destination.first >= 0 && destination.second >= 0 && unavailable().isEmpty()
        ? m_document.panel(destination.first, destination.second) : nullptr;
    if (!target)
        return;
    if (!cueVisit) {
        if (m_selected != destination)
            selectPanel(destination.first, destination.second);
        return;
    }
    int const first = m_timeline->panelStart(destination.first, destination.second);
    auto const& visit = *cueVisit;
    if (first < 0 || first != visit.start || m_selected != visit.selectionBefore || m_timeline->frame() != visit.frameBefore
        || visit.cue.frame < 1 || visit.cue.frame > target->length || !target->reviewCues.contains(visit.cue))
        return;
    int const absolute = first + visit.cue.frame - 1;
    auto const* span = m_timeline->spanAt(absolute);
    if (span && qMakePair(span->shot, span->panel) == destination && absolute != m_timeline->frame())
        m_playback->seek(absolute);
}
