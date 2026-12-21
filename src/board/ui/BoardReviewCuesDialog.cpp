#include "board/ui/BoardReviewCuesDialog.h"

#include "board/model/BoardDocument.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QInputMethodEvent>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QTextDocument>
#include <QVBoxLayout>

#include <algorithm>

namespace BoardReviewCuesDialog {
namespace {
using Text = BoardWindow;

QLabel* plain(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

class CueText final : public QPlainTextEdit {
public:
    using QPlainTextEdit::QPlainTextEdit;
    bool composing() const { return m_composing; }
    std::function<void()> onComposition;
protected:
    void inputMethodEvent(QInputMethodEvent* event) override
    {
        m_composing = !event->preeditString().isEmpty();
        QPlainTextEdit::inputMethodEvent(event);
        if (onComposition)
            onComposition();
    }
private:
    bool m_composing = false;
};
}

Result show(QDialog& parent, BoardDocument& document, BoardPlayback& playback, Panel const& panel,
            std::function<QString()> const& ownerBlock, bool& applying)
{
    auto items = panel.existing;
    Result result;
    QDialog dialog(&parent);
    dialog.setObjectName(QStringLiteral("BoardReviewCuesDialog"));
    dialog.setWindowTitle(Text::tr("Private Frame Cues"));
    auto* const column = new QVBoxLayout(&dialog);
    column->addWidget(plain(Text::tr("%1  |  Hold: frames 1 to %2").arg(panel.label).arg(panel.length), &dialog));
    column->addWidget(plain(Text::tr("Saved only with the full board. Anyone with a copy can read the cues."), &dialog));

    auto* const list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("BoardReviewCuesList"));
    list->setAccessibleName(Text::tr("Exact panel frames and their current project frames"));
    list->setUniformItemSizes(true);
    list->setMinimumHeight(62);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    column->addWidget(list, 1);

    auto* const addRow = new QHBoxLayout;
    auto* const frame = new QLineEdit(QString::number(panel.playheadLocal > 0 ? panel.playheadLocal : 1), &dialog);
    frame->setObjectName(QStringLiteral("BoardReviewCuesLocalFrame"));
    frame->setAccessibleName(Text::tr("One-based panel frame for a new cue"));
    frame->setMaximumWidth(105);
    frame->setMaxLength(12);
    auto* const validator = new QIntValidator(1, panel.length, frame);
    QLocale numbers;
    numbers.setNumberOptions(numbers.numberOptions() | QLocale::RejectGroupSeparator | QLocale::OmitGroupSeparator);
    validator->setLocale(numbers);
    frame->setValidator(validator);
    frame->setText(numbers.toString(panel.playheadLocal > 0 ? panel.playheadLocal : 1));
    auto* const fieldName = new QLabel(Text::tr("&Panel frame:"), &dialog);
    fieldName->setBuddy(frame);
    auto* const add = new QPushButton(Text::tr("Add Cue"), &dialog);
    add->setObjectName(QStringLiteral("BoardReviewCuesAdd"));
    auto* const fromPlayhead = new QPushButton(Text::tr("Add at Playhead"), &dialog);
    fromPlayhead->setObjectName(QStringLiteral("BoardReviewCuesAddAtPlayhead"));
    fromPlayhead->setToolTip(panel.playheadLocal > 0 ? Text::tr("Add a cue at panel frame %1.").arg(panel.playheadLocal)
        : Text::tr("The playhead is not within this exact panel."));
    addRow->addWidget(fieldName);
    addRow->addWidget(frame, 1);
    addRow->addWidget(add);
    addRow->addWidget(fromPlayhead);
    addRow->addStretch();
    column->addLayout(addRow);

    auto* const text = new CueText(&dialog);
    text->setObjectName(QStringLiteral("BoardReviewCuesText"));
    text->setAccessibleName(Text::tr("Private cue text"));
    text->setPlaceholderText(Text::tr("Select or add a frame cue to edit its text."));
    text->setTabChangesFocus(true);
    text->setMinimumHeight(65);
    column->addWidget(text, 2);
    auto* const info = plain({}, &dialog);
    info->setObjectName(QStringLiteral("BoardReviewCuesFeedback"));
    column->addWidget(info);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const remove = buttons->addButton(Text::tr("Remove Cue"), QDialogButtonBox::ActionRole);
    auto* const go = buttons->addButton(Text::tr("Go to Cue"), QDialogButtonBox::ActionRole);
    auto* const apply = buttons->addButton(Text::tr("Apply Cues"), QDialogButtonBox::ApplyRole);
    remove->setObjectName(QStringLiteral("BoardReviewCuesRemove"));
    go->setObjectName(QStringLiteral("BoardReviewCuesGo"));
    apply->setObjectName(QStringLiteral("BoardReviewCuesApply"));
    for (auto* button : {add, fromPlayhead, remove, go, apply, buttons->button(QDialogButtonBox::Cancel)})
        button->setAutoDefault(false);
    column->addWidget(buttons);

    auto const guard = [&]() -> QString {
        if (QString const why = ownerBlock(); !why.isEmpty())
            return why;
        auto const* current = document.panel(panel.scene, panel.panel);
        if (!current || current->length != panel.length || current->reviewCues != panel.existing
            || document.project().startFrame != panel.projectOffset)
            return Text::tr("The exact panel or its frame cues changed. Close and open the cues again.");
        return {};
    };
    auto const contains = [&](int at) { return at >= 0 && at < items.size(); };
    auto const rowText = [&](BoardReviewCue const& cue) {
        return cue.frame <= panel.length
            ? Text::tr("Panel frame %1  |  Project frame %2").arg(cue.frame)
                .arg(BoardFrameNumbers::display(panel.projectOffset, qint64(panel.start) + cue.frame - 1))
            : Text::tr("Panel frame %1  |  Outside current hold").arg(cue.frame);
    };
    auto const refresh = [&] {
        QString why = guard();
        bool const live = why.isEmpty(), composing = text->composing();
        int const at = list->currentRow();
        auto const wanted = live && !composing ? BoardReviewCues::canonical(items, &why) : std::nullopt;
        bool const changed = wanted && *wanted != panel.existing;
        bool const fits = items.size() < BoardReviewCues::maxPerPanel;
        list->setEnabled(live && !composing);
        frame->setEnabled(live && !composing);
        text->setReadOnly(!live || !contains(at));
        add->setEnabled(live && !composing && fits && frame->hasAcceptableInput());
        fromPlayhead->setEnabled(live && !composing && fits && panel.playheadLocal > 0);
        remove->setEnabled(live && !composing && contains(at));
        apply->setEnabled(changed);
        go->setEnabled(live && wanted && !changed && contains(at) && items[at].frame <= panel.length);
        if (why.isEmpty()) {
            if (composing)
                why = Text::tr("Finish entering text before applying, switching cues, or going to a frame.");
            else if (changed)
                why = Text::tr("Unapplied changes. Apply Cues to keep them, or Cancel.");
            else if (contains(at) && items[at].frame > panel.length)
                why = Text::tr("This cue is kept at its original panel frame. It cannot be reached within the current hold.");
            else if (items.isEmpty())
                why = Text::tr("No frame cues. Choose a panel frame or add at the playhead.");
            else
                why = Text::tr("Up to eight cues, one per panel frame and 500 characters each.");
        }
        info->setText(why);
    };
    auto const loadRow = [&] {
        int const at = list->currentRow();
        {
            QSignalBlocker const silence(text);
            text->setPlainText(contains(at) ? items[at].text : QString());
        }
        refresh();
    };
    auto const rebuild = [&](int at) {
        {
            QSignalBlocker const silence(list);
            list->clear();
            for (auto const& cue : items) {
                QString const label = rowText(cue);
                auto* const row = new QListWidgetItem(label, list);
                row->setData(Qt::AccessibleTextRole, label);
                row->setData(Qt::UserRole, cue.frame);
            }
            if (contains(at))
                list->setCurrentRow(at);
        }
        loadRow();
    };
    auto const insert = [&](int local) {
        if (!guard().isEmpty() || text->composing() || local < 1 || local > panel.length
            || items.size() >= BoardReviewCues::maxPerPanel)
            return;
        auto const it = std::lower_bound(items.cbegin(), items.cend(), local,
            [](BoardReviewCue const& cue, int value) { return cue.frame < value; });
        int const at = int(it - items.cbegin());
        if (it == items.cend() || it->frame != local)
            items.insert(at, BoardReviewCue{local, {}});
        rebuild(at);
        text->setFocus(Qt::OtherFocusReason);
    };
    QObject::connect(list, &QListWidget::currentRowChanged, &dialog, loadRow);
    QObject::connect(text, &QPlainTextEdit::textChanged, &dialog, [&] {
        int const at = list->currentRow();
        if (contains(at))
            items[at].text = text->document()->toRawText();
        refresh();
    });
    text->onComposition = refresh;
    QObject::connect(frame, &QLineEdit::textChanged, &dialog, refresh);
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        if (frame->hasAcceptableInput())
            insert(numbers.toInt(frame->text()));
    });
    QObject::connect(fromPlayhead, &QPushButton::clicked, &dialog, [&] { insert(panel.playheadLocal); });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        int const at = list->currentRow();
        if (!guard().isEmpty() || text->composing() || !contains(at))
            return;
        items.removeAt(at);
        rebuild(std::min(at, int(items.size()) - 1));
        (items.isEmpty() ? static_cast<QWidget*>(frame) : list)->setFocus(Qt::OtherFocusReason);
    });
    QObject::connect(go, &QPushButton::clicked, &dialog, [&] {
        int const at = list->currentRow();
        auto const wanted = BoardReviewCues::canonical(items);
        if (!guard().isEmpty() || text->composing() || !wanted || *wanted != panel.existing
            || !contains(at) || items[at].frame > panel.length) {
            refresh();
            return;
        }
        result.visit = (*wanted)[at];
        dialog.accept();
    });
    QObject::connect(apply, &QPushButton::clicked, &dialog, [&] {
        QString why = guard();
        if (why.isEmpty() && !text->composing()) {
            QScopedValueRollback const local(applying, true);
            if (document.setPanelReviewCues(panel.scene, panel.panel, panel.existing, items, &why)) {
                result.applied = true;
                dialog.accept();
                return;
            }
        }
        refresh();
        if (!why.isEmpty())
            info->setText(why);
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(&document, &BoardDocument::projectChanged, &dialog, refresh);
    QObject::connect(&document, &BoardDocument::projectAboutToReset, &dialog, refresh);
    QObject::connect(&document, &BoardDocument::panelReviewNoteChanged, &dialog, refresh);
    QObject::connect(&document, &BoardDocument::panelReviewStatusChanged, &dialog, refresh);
    QObject::connect(&document, &BoardDocument::panelReviewCuesChanged, &dialog, [&] { if (!applying) refresh(); });
    QObject::connect(&playback, &BoardPlayback::playingChanged, &dialog, refresh);
    QObject::connect(&playback, &BoardPlayback::frameChanged, &dialog, refresh);

    rebuild(items.isEmpty() ? -1 : 0);
    (items.isEmpty() ? static_cast<QWidget*>(frame) : list)->setFocus(Qt::OtherFocusReason);
    QRect const area = dialog.screen()->availableGeometry().adjusted(12, 12, -12, -16);
    dialog.resize(QSize(570, 407).boundedTo(area.size()));
    dialog.move(area.center() - QPoint(dialog.width() / 2, dialog.height() / 2));
    int const outcome = dialog.exec();
    text->onComposition = {};
    return outcome == QDialog::Accepted ? result : Result{};
}
}
