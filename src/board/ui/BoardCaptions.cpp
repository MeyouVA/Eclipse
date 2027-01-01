#include "board/ui/BoardCaptions.h"
#include "actions/widgets/ElidedLabel.h"
#include "board/model/BoardDocument.h"
#include "actions/manager/ActionManager.h"
#include "actions/theme/Theme.h"

#include <QEvent>
#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QFocusEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QPlainTextEdit>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextLayout>
#include <QTextDocument>
#include <QTextEdit>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {
void setIdentityHelp(QWidget& field, QString const& identity)
{
    QString const tip = Qt::mightBeRichText(identity)
        ? QStringLiteral("<qt><span style=\"white-space: pre-wrap;\">%1</span></qt>")
              .arg(identity.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")))
        : identity;
    if (field.toolTip() != tip) {
        // A panel can change under the pointer, for example during playback.
        if (!field.toolTip().isEmpty() && field.toolTip() == QToolTip::text())
            QToolTip::hideText();
        field.setToolTip(tip);
    }
    if (field.accessibleDescription() != identity)
        field.setAccessibleDescription(identity);
}
}  // namespace

class BoardPanelDurationSpinBox final : public QSpinBox {
public:
    using QSpinBox::QSpinBox;
    int inputValue() const { return valueFromText(text()); }
    QLineEdit* editor() const { return lineEdit(); }

    void setPanelDuration(int value)
    {
        if (m_accepting)
            m_accepting->rejected.reset();
        setValue(value);
    }

    void retainDurationDraft(int committed)
    {
        if (m_accepting)
            m_accepting->rejected = committed;
        else
            restoreDraft(captureDraft(), committed);
    }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            acceptNative([&] { QSpinBox::keyPressEvent(event); });
        else
            QSpinBox::keyPressEvent(event);
    }

    void focusOutEvent(QFocusEvent* event) override
    {
        acceptNative([&] { QSpinBox::focusOutEvent(event); });
    }

private:
    struct Draft {
        QString text;
        int cursor;
        int anchor;
        std::optional<int> rejected;
    };

    Draft captureDraft() const
    {
        auto const* input = editor();
        int const cursor = input->cursorPosition();
        int const start = input->selectionStart();
        int const anchor = start < 0 ? cursor : cursor == start ? input->selectionEnd() : start;
        return {input->text(), cursor, anchor, {}};
    }

    void restoreDraft(Draft const& draft, int committed)
    {
        QSignalBlocker const pause(this);
        setValue(committed);
        editor()->setText(draft.text);
        editor()->setModified(true);
        if (draft.anchor == draft.cursor)
            editor()->setCursorPosition(draft.cursor);
        else
            editor()->setSelection(draft.anchor, draft.cursor - draft.anchor);
    }

    template <class Deliver> void acceptNative(Deliver deliver)
    {
        // Qt normalizes the field on Return and focus-out before emitting editingFinished.
        if (signalsBlocked()) {
            deliver();
            return;
        }
        auto draft = captureDraft();
        QScopedValueRollback<Draft*> const accepting(m_accepting, &draft);
        deliver();
        if (draft.rejected)
            restoreDraft(draft, *draft.rejected);
    }

    Draft* m_accepting = nullptr;
};

namespace {
void updateDurationHint(QLabel& label, BoardPanelDurationSpinBox const& spin, BoardPanel const* panel, double fps)
{
    QString shown, help;
    if (panel) {
        QString const applied = Storyboard::duration(panel->length, fps, true);
        shown = applied;
        help = BoardCaptions::tr("Applied duration: %1.").arg(applied);
        if (spin.hasAcceptableInput()) {
            int const proposed = spin.inputValue();
            if (proposed != panel->length) {
                QString const preview = Storyboard::duration(proposed, fps, true);
                shown = preview + QLatin1Char('*');
                // Do not let a temporary value widen the Inspector or show a partial timecode.
                auto const metrics = label.fontMetrics();
                int const inset = 2 * (label.margin() + label.frameWidth());
                int const room = std::max(label.minimumWidth() - inset, metrics.horizontalAdvance(applied));
                if (metrics.horizontalAdvance(shown) > room)
                    shown = QStringLiteral("\u2026*");
                help = BoardCaptions::tr("Preview duration: %1. Applied duration: %2. The edit has not been applied.")
                    .arg(preview, applied);
            }
        } else {
            help += QLatin1Char(' ') + BoardCaptions::tr("Enter a valid duration in frames to preview it.");
        }
    }
    if (label.text() != shown)
        label.setText(shown);
    setIdentityHelp(label, help);
}
}  // namespace

class BoardPanelNameEdit final : public QLineEdit {
public:
    explicit BoardPanelNameEdit(QWidget* parent) : QLineEdit(parent)
    {
        connect(this, &QLineEdit::editingFinished, this, [this] { m_resumed = false; });
    }
    void setResumedDraft(bool resumed) { m_resumed = resumed; }

protected:
    void focusOutEvent(QFocusEvent* event) override
    {
        QLineEdit::focusOutEvent(event);
        auto const* popup = QApplication::activePopupWidget();
        bool const ownMenu = event->reason() == Qt::PopupFocusReason && popup && popup->parentWidget() == this;
        // Qt cleared its own editing flag when the close question first took focus.
        if (m_resumed && !signalsBlocked() && !ownMenu) {
            m_resumed = false;
            emit editingFinished();
        }
    }

private:
    bool m_resumed = false;
};

class BoardCaptionEdit final : public QPlainTextEdit {
public:
    BoardCaptionEdit(QScrollArea& scroll, QWidget* parent) : QPlainTextEdit(parent), m_scroll(scroll) {}

protected:
    void focusInEvent(QFocusEvent* event) override
    {
        QPlainTextEdit::focusInEvent(event);
        if (event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason)
            revealCaret();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        int const position = textCursor().position();
        int const anchor = textCursor().anchor();
        int const revision = document()->revision();
        QPlainTextEdit::keyPressEvent(event);
        if (event->isAccepted() && (textCursor().position() != position
                || textCursor().anchor() != anchor || document()->revision() != revision))
            revealCaret();
    }

private:
    void revealCaret()
    {
        if (!hasFocus() || !isVisible())
            return;
        auto const* const view = m_scroll.viewport();
        QRect const caret = cursorRect().translated(viewport()->mapTo(view, QPoint()));
        int const end = view->height() - 1;
        // The editor has already scrolled internally; reveal only the clipped part in the outer viewport.
        int const move = caret.top() < 0 ? caret.top() : std::max(0, caret.bottom() - end);
        if (move != 0) {
            auto* const bar = m_scroll.verticalScrollBar();
            bar->setValue(bar->value() + move);
        }
    }

    QScrollArea& m_scroll;
};

BoardCaptions::BoardCaptions(BoardDocument* document, QWidget* parent)
    : QWidget(parent), m_document(document), m_sceneField(new QLineEdit(this)), m_panelField(new BoardPanelNameEdit(this)),
      m_duration(new BoardPanelDurationSpinBox(this)), m_scroll(new QScrollArea(this)), m_durationHint(new QLabel(this)),
      m_selectionInfo(new QLabel(this)), m_soundtrack(new QToolBar(this))
{
    m_sceneField->setReadOnly(true);
    m_panelField->setReadOnly(true);
    m_panelField->setObjectName(QStringLiteral("BoardPanelLabel"));
    m_duration->setObjectName(QStringLiteral("BoardPanelDurationFrames"));
    m_duration->setRange(1, 1000000);
    m_duration->setKeyboardTracking(false);
    m_duration->setAccessibleName(tr("Duration in frames"));
    m_durationHint->setObjectName(QStringLiteral("BoardDurationTimecode"));
    m_durationHint->setAlignment(Qt::AlignCenter);
    m_durationHint->setAccessibleName(tr("Panel duration timecode"));
    m_durationHint->setMinimumWidth(79);
    m_durationHint->setMinimumHeight(25);
    auto* durationRow = new QHBoxLayout;
    durationRow->addWidget(m_durationHint);
    durationRow->addWidget(m_duration);
    durationRow->addStretch();
    auto* fields = new QWidget(m_scroll);
    m_fieldsLayout = new QVBoxLayout(fields);
    m_fieldsLayout->setContentsMargins(0, 0, 0, 0);
    m_fieldsLayout->setSpacing(8);
    m_scroll->setWidget(fields);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    // The caption editor scrolls; its viewport need only reserve two text lines.
    m_scroll->setMinimumHeight(2 * m_scroll->fontMetrics().lineSpacing());
    m_scroll->setObjectName(QStringLiteral("BoardCaptionScroll"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(5, 3, 5, 4);
    layout->setSpacing(4);
    m_metadata = new QFormLayout;
    m_metadata->setContentsMargins(0, 0, 0, 0);
    m_metadata->setHorizontalSpacing(6);
    m_metadata->setVerticalSpacing(4);
    m_metadata->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    setCompactHeader(false);
    for (auto const& [text, field] : {qMakePair(tr("Scene:"), static_cast<QWidget*>(m_sceneField)),
                                     qMakePair(tr("Panel:"), static_cast<QWidget*>(m_panelField)),
                                     qMakePair(tr("Duration:"), static_cast<QWidget*>(m_duration))}) {
        auto* label = new QLabel(text, this);
        label->setBuddy(field);
        if (field != m_duration)
            m_metadata->addRow(label, field);
        else
            m_metadata->addRow(label, durationRow);
    }
    layout->addLayout(m_metadata);
    auto* selection = new QToolButton(this);
    selection->setText(tr("Selection Information"));
    selection->setCheckable(true);
    selection->setArrowType(Qt::RightArrow);
    selection->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    auto* selectionRow = new QHBoxLayout;
    selectionRow->addWidget(selection);
    selectionRow->addWidget(line, 1);
    layout->addLayout(selectionRow);
    m_selectionInfo->setWordWrap(true);
    m_selectionInfo->hide();
    layout->addWidget(m_selectionInfo);
    connect(selection, &QToolButton::toggled, this, [this, selection](bool open) {
        selection->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        m_selectionInfo->setVisible(open);
    });
    auto* sound = new QToolButton(this);
    sound->setObjectName(QStringLiteral("BoardInspectorSoundtrackSection"));
    sound->setText(tr("Soundtrack"));
    sound->setAccessibleName(tr("Project soundtrack"));
    sound->setCheckable(true);
    sound->setChecked(true);
    sound->setArrowType(Qt::DownArrow);
    sound->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto* soundStatus = new ElidedLabel(this);
    soundStatus->setObjectName(QStringLiteral("BoardInspectorSoundtrackStatus"));
    soundStatus->setTextFormat(Qt::PlainText);
    soundStatus->setWidthMode(ElidedLabel::WidthMode::Readout);
    soundStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    auto* soundRow = new QHBoxLayout;
    soundRow->addWidget(sound);
    soundRow->addWidget(soundStatus, 1);
    layout->addLayout(soundRow);
    // Refresh project sound independently of the selected panel and its draft.
    auto const showSound = [document, sound, soundStatus] {
        auto const& track = document->project().sound;
        QString const text = track.asset.isEmpty() ? tr("No audio attached")
            : track.muted ? tr("Muted: %1").arg(track.name) : track.name;
        QString const detail = track.asset.isEmpty() ? text
            : track.muted ? tr("%1 (muted)").arg(track.name) : tr("%1 (not muted)").arg(track.name);
        QString const description = tr("Project soundtrack for the entire storyboard, not the selected scene or panel.\n%1").arg(detail);
        if (soundStatus->fullText() == text && sound->accessibleDescription() == description)
            return;
        QString const tip = QStringLiteral("<qt><span style=\"white-space: pre-wrap;\">%1</span></qt>")
            .arg(description.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
        if (!sound->toolTip().isEmpty() && QToolTip::text() == sound->toolTip())
            QToolTip::hideText();
        sound->setAccessibleDescription(description);
        sound->setToolTip(tip);
        soundStatus->setFullText(text, tip);
    };
    connect(document, &BoardDocument::projectChanged, this, showSound);
    showSound();
    m_soundtrack->setObjectName(QStringLiteral("BoardInspectorSoundtrack"));
    m_soundtrack->setIconSize(QSize(16, 16));
    layout->addWidget(m_soundtrack);
    connect(sound, &QToolButton::toggled, this, [this, sound](bool open) {
        sound->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        m_soundtrack->setVisible(open);
    });
    layout->addWidget(m_scroll, 1);
    // Preview the numeric entry without changing when the existing spin box applies it.
    auto const showDurationPreview = [this] {
        updateDurationHint(*m_durationHint, *m_duration, m_document->panel(m_shot, m_panel), m_document->project().fps);
    };
    connect(m_duration->editor(), &QLineEdit::textChanged, this, showDurationPreview);
    connect(m_duration, &QSpinBox::valueChanged, this, showDurationPreview);
    connect(m_duration, &QSpinBox::editingFinished, this, &BoardCaptions::finishDurationEdit);
    connect(m_panelField, &QLineEdit::editingFinished, this, &BoardCaptions::commitPanelName);
    showPanel(-1, -1);
}

void BoardCaptions::commitFocusedPanelEdit()
{
    // The Save shortcut and toolbar can leave the active field focused.
    if (m_duration->hasFocus() && m_duration->hasAcceptableInput()) {
        m_duration->interpretText();
        commitDuration();
    } else if (m_panelField->hasFocus() && m_panelField->isModified()) {
        // The model refresh resets the line edit. Keep its caret and selection
        // when the saved spelling is unchanged and editing can continue.
        auto const text = m_panelField->text();
        int const cursor = m_panelField->cursorPosition();
        int const start = m_panelField->selectionStart();
        int const anchor = start < 0 ? cursor : cursor == start ? m_panelField->selectionEnd() : start;
        commitPanelName();
        if (m_panelField->text() == text) {
            if (anchor == cursor)
                m_panelField->setCursorPosition(cursor);
            else
                m_panelField->setSelection(anchor, cursor - anchor);
        }
    }
}

bool BoardCaptions::hasUncommittedPanelEdit() const
{
    auto const* current = m_document->panel(m_shot, m_panel);
    return current && ((m_duration->editor()->isModified()
            && (!m_duration->hasAcceptableInput() || m_duration->inputValue() != current->length))
        || (!m_panelField->isReadOnly() && m_panelField->isModified()
            && m_panelField->text().trimmed() != current->name));
}

bool BoardCaptions::panelFieldHasFocus() const
{
    return m_duration->hasFocus() || m_duration->editor()->hasFocus()
        || (!m_panelField->isReadOnly() && m_panelField->hasFocus());
}

bool BoardCaptions::hasCaptionPreedit() const
{
    for (auto const* editor : m_editors) {
        auto const* layout = editor->textCursor().block().layout();
        if (layout && !layout->preeditAreaText().isEmpty())
            return true;
    }
    return false;
}

std::optional<BoardCaptions::PendingPanelEdit> BoardCaptions::pendingPanelEdit() const
{
    auto const* current = m_document->panel(m_shot, m_panel);
    if (!current)
        return std::nullopt;
    QWidget* editor = nullptr;
    QLineEdit* line = nullptr;
    std::optional<int> frames;
    if (m_duration->hasFocus() && m_duration->hasAcceptableInput()) {
        int const proposed = m_duration->inputValue();
        if (!m_document->canSetPanelLength(m_shot, m_panel, proposed))
            return std::nullopt;
        frames = proposed;
        editor = m_duration;
        line = m_duration->editor();
    } else if (m_panelField->hasFocus() && !m_panelField->isReadOnly() && m_panelField->isModified()
        && m_panelField->text().trimmed() != current->name) {
        editor = line = m_panelField;
    } else {
        return std::nullopt;
    }
    int const caret = line->cursorPosition();
    int const start = line->selectionStart();
    int const anchor = start < 0 ? caret : caret == start ? line->selectionEnd() : start;
    return PendingPanelEdit{m_shot, m_panel, editor, line, line->text(), caret, anchor, frames};
}

bool BoardCaptions::matchesPendingPanelEdit(PendingPanelEdit const& edit) const
{
    if (edit.shot != m_shot || edit.panel != m_panel)
        return false;
    // The spin box may canonicalize the same input (e.g. leading zeroes) on focus-out.
    if (edit.frames)
        return edit.editor == m_duration && m_duration->hasAcceptableInput() && m_duration->inputValue() == *edit.frames;
    return edit.editor == m_panelField && !m_panelField->isReadOnly() && m_panelField->text() == edit.text;
}

void BoardCaptions::resumePanelEdit(PendingPanelEdit const& edit)
{
    if (edit.shot != m_shot || edit.panel != m_panel || !edit.editor->isVisible())
        return;
    edit.editor->setFocus(Qt::OtherFocusReason);
    if (edit.line->text() != edit.text)
        edit.line->setText(edit.text);
    edit.line->setModified(true);
    if (edit.line == m_panelField)
        m_panelField->setResumedDraft(true);
    if (edit.anchor == edit.caret)
        edit.line->setCursorPosition(edit.caret);
    else
        edit.line->setSelection(edit.anchor, edit.caret - edit.anchor);
}

void BoardCaptions::discardPanelEdit(PendingPanelEdit const& edit)
{
    if (edit.shot != m_shot || edit.panel != m_panel)
        return;
    if (edit.frames) {
        if (auto const* current = m_document->panel(m_shot, m_panel))
            m_duration->setValue(current->length);
    } else {
        updatePanelLabel();
    }
}

void BoardCaptions::setStandaloneDurationBlock(std::function<bool()> blocked)
{
    m_blockStandaloneDuration = std::move(blocked);
}

void BoardCaptions::finishDurationEdit()
{
    if (m_blockStandaloneDuration && m_document->canSetPanelLength(m_shot, m_panel, m_duration->value())) {
        int const committed = m_document->panel(m_shot, m_panel)->length;
        if (m_blockStandaloneDuration()) {
            m_duration->retainDurationDraft(committed);
            return;
        }
    }
    commitDuration();
}

void BoardCaptions::commitDuration()
{
    if (!m_document->setPanelLength(m_shot, m_panel, m_duration->value()))
        if (auto const* current = m_document->panel(m_shot, m_panel))
            m_duration->setValue(current->length);
}

void BoardCaptions::commitPanelName()
{
    if (!m_panelField->isReadOnly() && !m_document->setPanelName(m_shot, m_panel, m_panelField->text()))
        updatePanelLabel();
}

void BoardCaptions::showPanel(int shot, int panel)
{
    if (m_captionCommands && (m_shot != shot || m_panel != panel || m_captionCommandsProject != m_document->path()))
        m_captionCommands->hide();
    clearMatchHighlight();
    m_editing = nullptr;
    m_shot = shot;
    m_panel = panel;
    auto const* current = m_document->panel(shot, panel);
    auto const& project = m_document->project();
    QStringList fields = project.captionFields;
    qsizetype const dialog = fields.indexOf(QStringLiteral("Dialog"));
    if (dialog > 0)
        fields.move(dialog, 0);
    if (m_fields != fields)
        rebuildFields(fields);
    m_sceneField->setText(current ? project.shots[shot].name : QString());
    updatePanelLabel();
    m_duration->setEnabled(current != nullptr);
    m_duration->setPanelDuration(current ? current->length : 1);
    updateDurationHint(*m_durationHint, *m_duration, current, project.fps);
    m_duration->setToolTip(tr("Duration in frames"));
    if (current) {
        auto const& scene = project.shots[shot];
        m_selectionInfo->setText(tr("Scene %1 · Panel %2 of %3 · %n layer(s)", nullptr, int(current->layers.size()))
            .arg(scene.name).arg(panel + 1).arg(scene.panels.size()));
    } else {
        m_selectionInfo->setText(tr("No panel selected"));
    }
    readCaptionText(false);
}

void BoardCaptions::refreshCaptionText()
{
    readCaptionText(true);
}

void BoardCaptions::readCaptionText(bool changedOnly)
{
    auto const* current = m_document->panel(m_shot, m_panel);
    m_displayedCaptionText.resize(m_fields.size());
    for (qsizetype i = 0; i < m_fields.size(); ++i) {
        QString text;
        if (current)
            for (auto const& caption : current->captions)
                if (caption.field.compare(m_fields[i], Qt::CaseInsensitive) == 0) {
                    text = caption.text;
                    break;
                }
        // QTextDocument normalizes line endings and some spaces; compare the last raw model value first.
        if (changedOnly && m_displayedCaptionText[i] == text)
            continue;
        m_displayedCaptionText[i] = text;
        auto* editor = m_editors[i];
        QSignalBlocker const block(editor);
        if (changedOnly) {
            if (editor == m_editing)
                m_editing = nullptr;
            editor->setExtraSelections({});
        }
        editor->setEnabled(current != nullptr);
        if (editor->toPlainText() != text)
            editor->setPlainText(text);
    }
}

void BoardCaptions::setCustomPanelNames(bool enabled)
{
    m_customPanelNames = enabled;
    updatePanelLabel();
}

bool BoardCaptions::compactHeader() const
{
    return m_metadata->rowWrapPolicy() == QFormLayout::WrapLongRows;
}

void BoardCaptions::setCompactHeader(bool compact)
{
    auto const policy = compact ? QFormLayout::WrapLongRows : QFormLayout::WrapAllRows;
    if (m_metadata->rowWrapPolicy() == policy)
        return;
    m_metadata->setRowWrapPolicy(policy);
    layout()->invalidate();
    updateGeometry();
}

void BoardCaptions::setFindAction(QAction* action) { m_findAction = action; }

void BoardCaptions::setSoundtrackActions(QList<QAction*> const& actions)
{
    for (auto* action : actions)
        if (action)
            m_soundtrack->addAction(action);
}

void BoardCaptions::highlightMatch(QString const& field, int position, int length)
{
    clearMatchHighlight();
    for (qsizetype i = 0; i < m_fields.size(); ++i) {
        if (m_fields[i].compare(field, Qt::CaseInsensitive) != 0)
            continue;
        auto* editor = m_editors[i];
        if (position < 0 || length <= 0 || position + length >= editor->document()->characterCount())
            return;
        QTextCursor cursor = editor->textCursor();
        cursor.setPosition(position);
        cursor.setPosition(position + length, QTextCursor::KeepAnchor);
        editor->setTextCursor(cursor);
        QTextEdit::ExtraSelection highlight;
        highlight.cursor = cursor;
        highlight.format.setBackground(editor->palette().highlight());
        highlight.format.setForeground(editor->palette().highlightedText());
        editor->setExtraSelections({highlight});
        m_scroll->ensureWidgetVisible(editor);
        editor->ensureCursorVisible();
        return;
    }
}

void BoardCaptions::clearMatchHighlight()
{
    for (auto* editor : m_editors) {
        auto const highlights = editor->extraSelections();
        if (highlights.isEmpty())
            continue;
        editor->setExtraSelections({});
        QTextCursor cursor = editor->textCursor();
        QTextCursor const match = highlights.first().cursor;
        if (cursor.selectionStart() == match.selectionStart() && cursor.selectionEnd() == match.selectionEnd()) {
            cursor.clearSelection();
            editor->setTextCursor(cursor);
        }
    }
}

void BoardCaptions::updatePanelLabel()
{
    m_panelField->setResumedDraft(false);
    auto const* panel = m_document->panel(m_shot, m_panel);
    if (!panel) {
        m_panelField->setReadOnly(true);
        m_panelField->setPlaceholderText({});
        m_panelField->clear();
        setIdentityHelp(*m_sceneField, {});
        setIdentityHelp(*m_panelField, {});
        return;
    }
    auto const& scene = m_document->project().shots[m_shot];
    bool const editable = m_customPanelNames && !scene.namesLocked;
    QString const position = tr("%1 / %2").arg(m_panel + 1).arg(scene.panels.size());
    QString const name = panel->name.trimmed();
    QString const sceneIdentity = tr("Scene %1: %2").arg(QString::number(m_shot + 1), scene.name);
    QString panelIdentity = tr("%1\nPanel %2 of %3")
        .arg(sceneIdentity, QString::number(m_panel + 1), QString::number(scene.panels.size()));
    if (!name.isEmpty())
        panelIdentity += QLatin1Char('\n') + tr("Applied panel name: %1").arg(name);
    setIdentityHelp(*m_sceneField, sceneIdentity);
    setIdentityHelp(*m_panelField, panelIdentity);
    m_panelField->setReadOnly(!editable);
    m_panelField->setPlaceholderText(editable ? position : QString());
    m_panelField->setText(editable ? name : (name.isEmpty() ? position : tr("%1 (%2)").arg(name, position)));
}

void BoardCaptions::rebuildFields(QStringList const& fields)
{
    m_editing = nullptr;
    while (auto* item = m_fieldsLayout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_editors.clear();
    m_fields = fields;
    QString const resources = ActionManager::defaultDirectory();
    auto const defaults = Storyboard::defaultCaptionFields();
    for (auto const& field : m_fields) {
        auto* section = new QWidget(m_scroll->widget());
        auto* sectionLayout = new QVBoxLayout(section);
        sectionLayout->setContentsMargins(0, 0, 0, 0);
        sectionLayout->setSpacing(0);
        auto* header = new QWidget(section);
        header->setObjectName(QStringLiteral("BoardCaptionHeading"));
        auto* row = new QHBoxLayout(header);
        row->setContentsMargins(10, 1, 3, 1);
        row->setSpacing(3);
        // A custom field name must not push the commands out of the shared caption viewport.
        auto* const custom = defaults.contains(field, Qt::CaseInsensitive) ? nullptr : new ElidedLabel(header);
        QLabel* const label = custom ? custom : new QLabel(field, header);
        label->setTextFormat(Qt::PlainText);
        if (custom) {
            custom->setWidthMode(ElidedLabel::WidthMode::Readout);
            custom->setFullText(field, QStringLiteral("<qt>%1</qt>").arg(field.toHtmlEscaped()));
        }
        auto* editor = new BoardCaptionEdit(*m_scroll, section);
        editor->setObjectName(QStringLiteral("BoardCaptionEditor"));
        editor->setAccessibleName(field);
        editor->setUndoRedoEnabled(false);
        editor->setTabChangesFocus(true);
        editor->setMinimumHeight(59);
        editor->installEventFilter(this);
        label->setBuddy(editor);
        row->addWidget(label, 1);
        auto* copy = new QToolButton(header);
        copy->setIcon(Theme::icon(resources, QStringLiteral("edit/copy")));
        copy->setIconSize(QSize(14, 14));
        copy->setToolTip(tr("Copy caption"));
        copy->setAccessibleName(copy->toolTip());
        connect(copy, &QToolButton::clicked, editor, [editor] { QApplication::clipboard()->setText(editor->toPlainText()); });
        row->addWidget(copy);
        auto* more = new QToolButton(header);
        more->setText(QStringLiteral("⋮"));
        more->setToolTip(tr("Caption commands"));
        more->setAccessibleName(more->toolTip());
        Theme::face(*more, "misc/more", 14);
        connect(more, &QToolButton::clicked, editor, [this, more, editor] {
            int const shot = m_shot, panel = m_panel;
            QString const project = m_document->path();
            QPointer<QMenu> const menu(new QMenu(more));
            m_captionCommands = menu;
            m_captionCommandsProject = project;
            menu->addAction(tr("Select All Text"), editor, [this, editor, shot, panel, project] {
                if (m_shot != shot || m_panel != panel || m_document->path() != project || !editor->isEnabled())
                    return;
                editor->setFocus();
                editor->selectAll();
            });
            if (m_findAction)
                menu->addAction(m_findAction);
            menu->exec(more->mapToGlobal(more->rect().bottomLeft()));
            if (m_captionCommands == menu)
                m_captionCommands.clear();
            if (menu)
                menu->deleteLater();
        });
        row->addWidget(more);
        sectionLayout->addWidget(header);
        sectionLayout->addWidget(editor, 1);
        m_fieldsLayout->addWidget(section, 1);
        m_editors.push_back(editor);
        connect(editor, &QPlainTextEdit::textChanged, this, [this, editor, field] { storeText(editor, field); });
    }
}

bool BoardCaptions::eventFilter(QObject* object, QEvent* event)
{
    if (event->type() == QEvent::FocusOut && object == m_editing)
        m_editing = nullptr;
    if (event->type() == QEvent::ShortcutOverride) {
        auto const* key = static_cast<QKeyEvent const*>(event);
        if (key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo)
            || key->keyCombination() == QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_Z)) {
            event->ignore();
            return true;
        }
    }
    return QWidget::eventFilter(object, event);
}

void BoardCaptions::storeText(QPlainTextEdit* editor, QString const& field)
{
    clearMatchHighlight();
    if (editor != m_editing) {
        m_editing = editor;
        ++m_session;
    }
    QScopedValueRollback<bool> const writing(m_writing, true);
    QString const text = editor->toPlainText();
    if (m_document->setCaption(m_shot, m_panel, field, text, m_session)) {
        qsizetype const index = m_editors.indexOf(editor);
        if (index >= 0 && index < m_displayedCaptionText.size())
            m_displayedCaptionText[index] = text;
    }
}

void BoardCaptions::editFields(bool add)
{
    if (!m_document->panel(m_shot, m_panel))
        return;
    bool accepted = false;
    if (add) {
        QString const field = QInputDialog::getText(this, tr("Add Caption Field"), tr("Field name"),
                                                   QLineEdit::Normal, {}, &accepted);
        if (accepted && !m_document->addCaptionField(field))
            QMessageBox::information(this, tr("Add Caption Field"), tr("Enter a unique name of 1–128 characters. A project can have up to 128 fields."));
        return;
    }
    QStringList fields = m_fields;
    auto const defaults = Storyboard::defaultCaptionFields();
    fields.removeIf([&](QString const& name) { return defaults.contains(name, Qt::CaseInsensitive); });
    if (fields.isEmpty()) {
        QMessageBox::information(this, tr("Remove Caption Field"), tr("There are no custom caption fields."));
        return;
    }
    QString const field = QInputDialog::getItem(this, tr("Remove Caption Field"), tr("Field name"), fields, 0, false, &accepted);
    if (accepted && QMessageBox::question(this, tr("Remove Caption Field"),
            tr("Remove “%1” and its text from every panel?").arg(field)) == QMessageBox::Yes)
        m_document->removeCaptionField(field);
}
