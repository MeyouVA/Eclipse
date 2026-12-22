#include "board/ui/BoardWindow.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"

#include <memory>
#include <optional>

#include <QCheckBox>
#include <QComboBox>
#include <QTextDocument>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QToolTip>

namespace {
constexpr int maxMatches = 2000;
enum class FindScope { Captions, PanelNames, SceneNames };

class FindResults final : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        auto const* current = currentItem();
        bool const activate = hasFocus() && current && current->isSelected()
            && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            && (event->modifiers() == Qt::NoModifier || event->modifiers() == Qt::KeypadModifier);
        QListWidget::keyPressEvent(event);
        // Native result activation must not also submit the dialog's default Find button.
        if (activate)
            event->accept();
    }
};
}

void BoardWindow::findInCaptions()
{
    if (auto* existing = findChild<QDialog*>(QStringLiteral("BoardFindCaptionDialog"))) {
        existing->show();
        existing->raise();
        existing->activateWindow();
        return;
    }
    if (m_document.path().isEmpty())
        return;
    auto* dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("BoardFindCaptionDialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->resize(620, 440);
    auto* layout = new QFormLayout(dialog);
    auto* query = new QLineEdit(dialog);
    query->setObjectName(QStringLiteral("BoardCaptionQuery"));
    auto* scope = new QComboBox(dialog);
    scope->setObjectName(QStringLiteral("BoardFindScope"));
    scope->setAccessibleName(tr("Search in"));
    scope->addItem(tr("Captions"), int(FindScope::Captions));
    scope->addItem(tr("Panel Names"), int(FindScope::PanelNames));
    scope->addItem(tr("Scene Names"), int(FindScope::SceneNames));
    auto* replacement = new QLineEdit(dialog);
    replacement->setObjectName(QStringLiteral("BoardCaptionReplacement"));
    auto* sensitive = new QCheckBox(tr("Match case"), dialog);
    sensitive->setObjectName(QStringLiteral("BoardCaptionMatchCase"));
    auto* results = new FindResults(dialog);
    results->setObjectName(QStringLiteral("BoardCaptionMatches"));
    auto* status = new QLabel(dialog);
    status->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto* find = buttons->addButton(tr("Find"), QDialogButtonBox::ActionRole);
    find->setObjectName(QStringLiteral("BoardFindCaptionButton"));
    auto* replace = buttons->addButton(tr("Replace All"), QDialogButtonBox::ActionRole);
    replace->setObjectName(QStringLiteral("BoardReplaceCaptionButton"));
    auto* preview = buttons->addButton(tr("Preview Replacements..."), QDialogButtonBox::ActionRole);
    preview->setObjectName(QStringLiteral("BoardCaptionReplacePreviewButton"));
    preview->setAutoDefault(false);
    preview->setToolTip(tr("Review literal changes and pick the exact caption fields to update."));
    layout->addRow(tr("Find"), query);
    layout->addRow(tr("Search in"), scope);
    layout->addRow(tr("Replace with"), replacement);
    layout->addRow(sensitive);
    layout->addRow(results);
    layout->addRow(status);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);

    auto sensitivity = [sensitive] { return sensitive->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive; };
    auto scopeKind = [scope] { return FindScope(scope->currentData().toInt()); };
    auto captionsOnly = [scopeKind] { return scopeKind() == FindScope::Captions; };
    QString const draftHint = tr("Use Go to Stage to finish or cancel the text before showing another panel.");
    auto const summaryBeforeDraft = std::make_shared<std::optional<QString>>();
    auto clearDraftHint = [status, draftHint, summaryBeforeDraft] {
        if (*summaryBeforeDraft && status->text() == draftHint)
            status->setText(**summaryBeforeDraft);
        summaryBeforeDraft->reset();
    };
    auto clearResults = [results] {
        // The finder is modeless; dismiss only a tooltip for a caption row we are removing.
        if (QToolTip::isVisible() && results->count() && results->item(0)->data(Qt::UserRole).toList().size() == 5) {
            QString const shown = QToolTip::text();
            for (int row = 0; row < results->count(); ++row) {
                if (results->item(row)->toolTip() == shown) {
                    QToolTip::hideText();
                    break;
                }
            }
        }
        results->clear();
    };
    auto clear = [this, status, query, find, replace, preview, captionsOnly, clearDraftHint, clearResults] {
        clearDraftHint();
        clearResults();
        m_captions->clearMatchHighlight();
        status->clear();
        bool const enabled = !m_document.path().isEmpty() && !query->text().isEmpty();
        find->setEnabled(enabled);
        replace->setEnabled(enabled && captionsOnly());
        preview->setEnabled(enabled && captionsOnly());
    };
    connect(query, &QLineEdit::textChanged, dialog, clear);
    connect(sensitive, &QCheckBox::toggled, dialog, clear);
    connect(&m_document, &BoardDocument::projectChanged, dialog, clear);
    connect(&m_document, &BoardDocument::panelCaptionBatchChanged, dialog, [captionsOnly, status, clearDraftHint, clearResults] {
        if (!captionsOnly())
            return;
        clearDraftHint();
        clearResults();
        status->clear();
    });
    auto updateScope = [dialog, layout, replacement, replace, preview, scopeKind, clear] {
        auto const kind = scopeKind();
        QString title = tr("Find in Captions");
        if (kind == FindScope::PanelNames)
            title = tr("Find Panel Names");
        else if (kind == FindScope::SceneNames)
            title = tr("Find Scene Names");
        dialog->setWindowTitle(title);
        bool const captions = kind == FindScope::Captions;
        layout->setRowVisible(replacement, captions);
        replace->setVisible(captions);
        preview->setVisible(captions);
        clear();
    };
    connect(scope, &QComboBox::currentIndexChanged, dialog, updateScope);
    updateScope();
    auto search = [this, query, results, status, sensitivity, scopeKind, clearDraftHint, clearResults] {
        clearDraftHint();
        clearResults();
        m_captions->clearMatchHighlight();
        QString const needle = query->text();
        if (needle.isEmpty())
            return;
        auto const mode = sensitivity();
        auto const kind = scopeKind();
        auto hasRoom = [results, status] {
            if (results->count() < maxMatches)
                return true;
            status->setText(tr("Showing the first %1 matches.").arg(maxMatches));
            return false;
        };
        auto addNameMatch = [results](QString const& label, int scene, int panel) {
            auto* item = new QListWidgetItem(label, results);
            item->setData(Qt::UserRole, QVariantList{scene, panel});
            item->setToolTip(Qt::mightBeRichText(label) ? QStringLiteral("<qt>%1</qt>").arg(label.toHtmlEscaped()) : label);
        };
        auto const& project = m_document.project();
        for (int s = 0; s < project.shots.size(); ++s) {
            auto const& shot = project.shots[s];
            if (kind == FindScope::SceneNames) {
                if (shot.panels.isEmpty() || !shot.name.contains(needle, mode))
                    continue;
                if (!hasRoom())
                    return;
                QString const position = tr("Scene %1").arg(s + 1);
                QString label = tr("%1 \u00b7 %2").arg(position, shot.name);
                if (!shot.sequence.trimmed().isEmpty())
                    label = tr("%1 \u00b7 Sequence %2").arg(label, shot.sequence);
                addNameMatch(label, s, 0);
                continue;
            }
            for (int p = 0; p < shot.panels.size(); ++p) {
                auto const& panel = shot.panels[p];
                QString const customName = panel.name.trimmed();
                QString const name = customName.isEmpty() ? QString::number(p + 1) : customName;
                if (kind == FindScope::PanelNames) {
                    if (!name.contains(needle, mode))
                        continue;
                    if (!hasRoom())
                        return;
                    // Keep the position visible even if a long name must elide.
                    QString const position = tr("Scene %1, Panel %2").arg(s + 1).arg(p + 1);
                    QString const label = customName.isEmpty()
                        ? tr("%1 \u00b7 %2").arg(position, shot.name)
                        : tr("%1 \u00b7 %2 \u00b7 %3").arg(position, name, shot.name);
                    addNameMatch(label, s, p);
                    continue;
                }
                for (auto const& caption : panel.captions) {
                    QString text = caption.text;
                    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
                    text.replace(u'\r', u'\n');
                    for (qsizetype at = text.indexOf(needle, 0, mode); at >= 0;
                         at = text.indexOf(needle, at + needle.size(), mode)) {
                        if (!hasRoom())
                            return;
                        qsizetype const from = std::max(qsizetype(0), at - 18);
                        QString const excerpt = text.mid(from, 78).simplified();
                        auto* item = new QListWidgetItem(tr("%1 · %2 · %3 — %4").arg(shot.name, name, caption.field, excerpt), results);
                        item->setData(Qt::UserRole, QVariantList{s, p, caption.field, int(at), int(needle.size())});
                        QString const position = tr("Scene %1, Panel %2").arg(s + 1).arg(p + 1);
                        item->setData(Qt::AccessibleDescriptionRole, position);
                        item->setToolTip(QStringLiteral("<qt>%1<br><span style=\"white-space: pre-wrap;\">%2</span></qt>")
                                             .arg(position.toHtmlEscaped(), item->text().toHtmlEscaped()));
                    }
                }
            }
        }
        status->setText(results->count() == 0 ? tr("No matches.") : tr("%n match(es).", nullptr, results->count()));
    };
    connect(find, &QPushButton::clicked, dialog, search);
    connect(query, &QLineEdit::returnPressed, dialog, search);
    auto showMatch = [this, status, draftHint, summaryBeforeDraft, clearDraftHint](QListWidgetItem* item, bool revisit) {
        if (!item)
            return;
        auto const values = item->data(Qt::UserRole).toList();
        bool const captionMatch = values.size() == 5;
        if (!captionMatch && values.size() != 2)
            return;
        int const scene = values[0].toInt(), panel = values[1].toInt();
        if (!m_document.panel(scene, panel))
            return;
        bool const alreadyCurrent = m_selected == qMakePair(scene, panel);
        if (revisit && alreadyCurrent && !*summaryBeforeDraft) {
            // Return from another page of the open Inspector without taking
            // focus from Find. Reopening a detached dock can activate it.
            if (!captionMatch || m_playback->playing() || m_captions->isVisible()
                || !m_captionDock->isVisible() || m_captionDock->visibleRegion().isEmpty())
                return;
        }
        // Browsing Find results must not accept or detach live Stage text.
        if (!alreadyCurrent && m_stage->canvas()->textEntryActive()) {
            if (!*summaryBeforeDraft)
                *summaryBeforeDraft = status->text();
            status->setText(draftHint);
            return;
        }
        clearDraftHint();
        m_playback->stop();
        // Reveal a matching caption without taking focus from the results.
        // Name results leave the current Inspector page and dock layout alone.
        if (captionMatch)
            revealView(QStringLiteral("captions"), false);
        if (m_selected != qMakePair(scene, panel))
            selectPanel(scene, panel);
        if (captionMatch)
            m_captions->highlightMatch(values[2].toString(), values[3].toInt(), values[4].toInt());
    };
    connect(results, &QListWidget::currentItemChanged, dialog, [showMatch](QListWidgetItem* item) {
        showMatch(item, false);
    });
    connect(results, &QListWidget::itemClicked, dialog, [this, results, summaryBeforeDraft, showMatch](QListWidgetItem* item) {
        // A rejected row stays selected and can be clicked again after resolving the draft.
        if (item == results->currentItem() && *summaryBeforeDraft && !m_stage->canvas()->textEntryActive())
            showMatch(item, false);
    });
    connect(results, &QListWidget::itemActivated, dialog, [this, results, summaryBeforeDraft, showMatch](QListWidgetItem* item) {
        // The modeless finder can still have this match selected after the board has moved elsewhere.
        if (item && item == results->currentItem() && item->isSelected()
            && (!*summaryBeforeDraft || !m_stage->canvas()->textEntryActive()))
            showMatch(item, true);
    });
    connect(replace, &QPushButton::clicked, dialog, [this, dialog, query, replacement, status, sensitivity, captionsOnly] {
        if (!captionsOnly())
            return;
        // A real caption edit reloads the Stage's artwork, even when it only
        // changes a different panel. Use the same matcher for legitimate no-ops.
        bool const stageTextPending = m_stage->canvas()->textEntryActive();
        auto const mode = stageTextPending ? BoardDocument::CaptionReplaceMode::ValidateOnly : BoardDocument::CaptionReplaceMode::Apply;
        QString error;
        int const changed = m_document.replaceCaptionText(query->text(), replacement->text(), sensitivity(), mode, &error);
        if (changed < 0)
            QMessageBox::warning(dialog, dialog->windowTitle(), error);
        else if (changed > 0 && stageTextPending)
            status->setText(tr("Use Go to Stage to finish or cancel the text before replacing captions."));
        else
            status->setText(changed == 0 ? tr("No captions changed.") : tr("Updated %n caption(s).", nullptr, changed));
    });
    connect(preview, &QPushButton::clicked, dialog, [this, preview, query, replacement, status, sensitivity, captionsOnly] {
        if (captionsOnly())
            showCaptionReplacePreview(*preview, *status, query->text(), replacement->text(), sensitivity());
    });
    dialog->show();
    query->setFocus();
}
