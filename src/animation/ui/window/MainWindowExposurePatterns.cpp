// Eclipse - a scene-session timing shelf for reviewed, exact-bank Timeline stamps.
#include "animation/ui/window/MainWindow.h"

#include "actions/manager/ActionManager.h"
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/timeline/Xsheet.h"
#include "animation/ui/window/ElidedLabel.h"
#include "animation/ui/window/ViewTitleBar.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QKeyEvent>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <memory>

namespace {

struct Pick {
    int layer = -1, id = 0, first = -1, last = -1, frame = -1;
    bool operator==(Pick const&) const = default;
};

struct PatternShelf {
    Document::ExposurePattern pattern;
    QString path;
    quint64 revision = 0;
};

class PatternsButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && hasFocus() && isEnabled()) {
            auto* const key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
                key->accept(); // Activate this button, including when Play is remapped to Space.
                return true;
            }
        }
        return QToolButton::event(event);
    }
};

class PatternDialog final : public QDialog {
public:
    using QDialog::QDialog;
    bool closedWhileActive() const { return m_activeClose; }

    void done(int result) override
    {
        m_activeClose = isActiveWindow();
        QDialog::done(result);
    }

private:
    bool m_activeClose = false;
};

struct ReviewState {
    Document::ExposurePattern selected;
    bool stale = false, applyRequested = false, restoreFocus = false;
};

QLabel* words(QWidget& dialog, QString const& text)
{
    auto* const label = new QLabel(text, &dialog);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

void literal(ElidedLabel& label, QString const& text)
{
    label.setFullText(text, QStringLiteral("<span>%1</span>").arg(text.toHtmlEscaped()));
}

} // namespace

QString MainWindow::exposurePatternsBlocker() const
{
    if (m_playTimer.isActive() || m_shuttleTimer.isActive() || m_mini || (m_shuttle && m_shuttle->isSliderDown()))
        return tr("Pause playback or stop shuttling before using Exposure Patterns.");
    if (m_dbReadOnly || !m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
        return tr("Use Exposure Patterns in an editable standalone Animation scene.");
    if (hasSceneTextEditor())
        return tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it.");
    if (m_timeline->hasPendingEntry() || (m_xsheet && m_xsheet->hasPendingEntry()))
        return tr("Finish or cancel the active Timeline or Xsheet entry first.");
    if ((m_canvas && m_canvas->planeInputActive()) || (drawingWindowView() && drawingWindowView()->planeInputActive()))
        return tr("Finish or cancel the drawing gesture first.");
    return {};
}

void MainWindow::addExposurePatterns(ViewTitleBar& bar)
{
    auto* const host = qobject_cast<QDockWidget*>(bar.parentWidget());
    if (!host)
        return;
    auto* const button = new PatternsButton(&bar);
    button->setObjectName(QStringLiteral("ExposurePatterns"));
    button->setProperty("viewUtility", true);
    button->setText(tr("Patterns"));
    button->setToolTip(tr("Exposure Patterns"));
    button->setAccessibleName(tr("Exposure Patterns"));
    button->setAccessibleDescription(tr("Capture held and blank Timeline cells, then stamp them into a separate empty span on the same drawing layer."));
    button->setFocusPolicy(Qt::TabFocus); // A pointer hit must not first accept or dismiss a pending field.
    button->setAutoRaise(true);
    button->setFixedHeight(20);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->hide();
    bar.setDockUtility(button);

    auto const shelf = std::make_shared<PatternShelf>();
    shelf->path = m_path;
    auto const clear = [this, shelf] {
        shelf->path = m_path;
        shelf->pattern = {};
        ++shelf->revision;
    };
    connect(m_document, &Document::resetDone, button, clear);
    connect(m_document, &Document::levelChanged, button, clear);
    connect(m_document, &Document::changed, button, [shelf] { ++shelf->revision; });
    connect(this, &QWidget::windowTitleChanged, button, [this, shelf, clear] {
        if (shelf->path != m_path)
            clear();
    });

    auto const selection = [this] {
        Pick pick;
        int const at = m_timeline->currentLayer();
        auto const& layers = m_document->scene().layers;
        if (at >= 0 && at < layers.size() && layers.at(at).kind == Layer::DrawingLayer
            && !layers.at(at).locked && m_timeline->hasContiguousDrawingCellSpan()
            && m_timeline->selectedLayers() == QVector<int>{at})
            pick = {at, layers.at(at).id, m_timeline->selectionFirstFrame(), m_timeline->selectionLastFrame(),
                    m_timeline->currentFrame()};
        return pick;
    };
    auto const place = [selection, button, &bar] {
        bool const show = selection().id > 0;
        if (show == button->isHidden()) {
            button->setVisible(show);
            bar.refresh();
        }
    };
    connect(m_document, &Document::changed, button, place);
    connect(m_timeline, &Timeline::currentCellChanged, button, place);
    connect(m_timeline, &Timeline::selectionChanged, button, place);
    connect(button, &QToolButton::clicked, this, [this, button, host, shelf, clear, selection] {
        if (m_reviewingExposurePatterns || QApplication::activeModalWidget())
            return;
        auto const report = [this, button = QPointer<QToolButton>(button)](QString const& message) {
            statusBar()->showMessage(message, 6500);
            if (button && button->isVisible() && button->window() != this)
                QToolTip::showText(button->mapToGlobal(QPoint(0, button->height())), message, button);
        };
        if (QString const issue = exposurePatternsBlocker(); !issue.isEmpty()) {
            report(issue);
            return;
        }
        if (shelf->path != m_path)
            clear();
        Pick const picked = selection();
        if (picked.id <= 0 || !m_timeline->hasTransformKeySpan() || !button->isVisible() || button->visibleRegion().isEmpty())
            return;
        Document* const document = m_document;
        auto const revision = shelf->revision;
        QString const path = m_path;
        auto const current = [this, button = QPointer<QToolButton>(button), shelf, selection, picked, document, revision, path] {
            return button && button->isVisible() && !button->visibleRegion().isEmpty()
                && m_document == document && m_path == path && shelf->revision == revision && selection() == picked && m_timeline->hasTransformKeySpan();
        };

        m_reviewingExposurePatterns = true;
        QPointer<QWidget> const priorFocus = QApplication::focusWidget();
        QPointer<QWidget> const ownerWindow = host->window();
        auto* const dialog = new PatternDialog(host);
        dialog->setObjectName(QStringLiteral("ExposurePatternsDialog"));
        dialog->setWindowTitle(tr("Exposure Patterns"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowModality(Qt::ApplicationModal);
        auto const state = std::make_shared<ReviewState>();
        QString const staleMessage = tr("The scene, selection or active edit changed. Close this dialog and select the cells again.");
        auto* const layout = new QVBoxLayout(dialog);
        layout->addWidget(words(*dialog, tr("Keep one timing pattern for this scene session. Capture selected Timeline cells, close this dialog, "
            "then select the same number of empty cells on the same layer and reopen it. Stamping uses the existing drawings and leaves keys in place.")));

        auto* const source = new ElidedLabel(dialog);
        source->setObjectName(QStringLiteral("ExposurePatternSource"));
        source->setTextFormat(Qt::PlainText);
        source->setWidthMode(ElidedLabel::WidthMode::Readout);
        layout->addWidget(source);

        auto* const table = new QTreeWidget(dialog);
        table->setObjectName(QStringLiteral("ExposurePatternMapping"));
        table->setAccessibleName(tr("Pattern source and proposed destination frames"));
        table->setHeaderLabels({tr("Source frames"), tr("Stamp frames"), tr("Existing drawing")});
        table->setRootIsDecorated(false);
        table->setUniformRowHeights(true);
        table->setMinimumSize(0, 68);
        for (int i : {0, 1})
            table->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
        table->header()->setSectionResizeMode(2, QHeaderView::Stretch);
        layout->addWidget(table, 1);

        auto* const feedback = words(*dialog, {});
        feedback->setObjectName(QStringLiteral("ExposurePatternStatus"));
        layout->addWidget(feedback);
        auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
        auto const add = [&](QString const& label, char const* object) {
            auto* const button = buttons->addButton(label, QDialogButtonBox::ActionRole);
            button->setObjectName(QLatin1String(object));
            button->setAutoDefault(false);
            return button;
        };
        auto* const capture = add(tr("&Capture Cells"), "ExposurePatternCapture");
        auto* const remove = add(tr("C&lear Capture"), "ExposurePatternClear");
        auto* const stamp = add(tr("&Apply Pattern"), "ExposurePatternStamp");
        buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

        QLocale const locale;
        auto const number = [locale](int n) { return locale.toString(n); };
        auto const frames = [number](int first, int last) {
            return first == last ? number(first + 1) : tr("%1 to %2").arg(number(first + 1), number(last + 1));
        };
        auto const hidden = [this, picked] {
            return picked.layer >= 0 && ((m_canvas && m_canvas->hiddenInView(picked.layer))
                || (drawingWindowView() && drawingWindowView()->hiddenInView(picked.layer)));
        };
        auto const refresh = [this, shelf, picked, document, current, source, table, feedback, capture, remove, stamp,
                              hidden, staleMessage, state, number, frames] {
            table->clear();
            state->selected = {};
            capture->setEnabled(false);
            stamp->setEnabled(false);
            remove->setEnabled(false);
            if (state->stale || !current()) {
                feedback->setText(staleMessage);
                return;
            }
            QString const blocked = exposurePatternsBlocker();
            if (!blocked.isEmpty() || hidden()) {
                feedback->setText(blocked.isEmpty() ? tr("Show this layer in Camera and Drawing before using its pattern.") : blocked);
                return;
            }
            bool const stored = !shelf->pattern.cells.isEmpty();
            state->selected = document->captureExposurePattern(picked.id, picked.first, picked.last);
            capture->setText(stored ? tr("&Replace Capture") : tr("&Capture Cells"));
            capture->setEnabled(state->selected.issue.isEmpty() && (!stored || state->selected != shelf->pattern));
            remove->setEnabled(stored);
            Document::ExposurePattern const& shown = stored ? shelf->pattern : state->selected;
            auto const& scene = document->scene();
            int const bank = scene.layerIndex(shown.layerId);
            bool sourceIdentified = false;
            if (bank >= 0 && !shown.cells.isEmpty()) {
                int const end = shown.first + int(shown.cells.size()) - 1;
                sourceIdentified = document->captureExposurePattern(shown.layerId, shown.first, end) == shown;
                literal(*source, (stored ? tr("Captured on layer %1, ID %2: %3. Frames %4.")
                                        : tr("Selected on layer %1, ID %2: %3. Frames %4."))
                    .arg(number(bank + 1), number(shown.layerId), scene.layers.at(bank).name, frames(shown.first, end)));
            } else {
                literal(*source, stored ? tr("The captured drawing layer is no longer available.") : tr("No pattern captured."));
            }
            QString const issue = stored ? document->exposurePatternStampIssue(shown, picked.id, picked.first, picked.last)
                                         : state->selected.issue;
            if (sourceIdentified) {
                auto const& layer = scene.layers.at(bank);
                bool const mapped = stored && picked.id == shown.layerId && picked.last - picked.first + 1 == shown.cells.size();
                for (int i = 0; i < shown.cells.size();) {
                    int j = i + 1;
                    while (j < shown.cells.size() && shown.cells.at(j) == shown.cells.at(i))
                        ++j;
                    int const drawing = layer.drawingAt(shown.first + i);
                    QString item = tr("Blank");
                    if (drawing != Layer::kNoDrawing) {
                        auto const& variant = layer.drawings.at(drawing).set;
                        item = variant.isEmpty() ? tr("Drawing %1: %2").arg(number(drawing + 1), layer.drawingLabel(drawing))
                            : tr("Drawing %1: %2 (%3)").arg(number(drawing + 1), layer.drawingLabel(drawing), variant);
                    }
                    auto* const row = new QTreeWidgetItem(table, {frames(shown.first + i, shown.first + j - 1),
                        mapped ? frames(picked.first + i, picked.first + j - 1) : QString(), item});
                    row->setToolTip(2, QStringLiteral("<span>%1</span>").arg(item.toHtmlEscaped()));
                    i = j;
                }
                table->scrollToTop();
            }
            if (stored && !sourceIdentified) {
                feedback->setText(tr("The captured cells are no longer valid. Select the source and replace the capture."));
            } else if (!issue.isEmpty()) {
                feedback->setText(issue);
            } else if (!stored) {
                feedback->setText(tr("Capture this selection without changing the scene or clipboard."));
            } else {
                feedback->setText(tr("Ready to stamp %1 cells. Blank rows stay blank. No drawings, keys or frames are added.").arg(shown.cells.size()));
                stamp->setEnabled(true);
            }
        };
        auto const invalidate = [state, refresh] {
            if (!state->stale) {
                state->stale = true;
                refresh();
            }
        };
        connect(document, &Document::changed, dialog, invalidate);
        connect(document, &Document::resetDone, dialog, invalidate);
        connect(document, &Document::levelChanged, dialog, invalidate);
        connect(document->undoStack(), &QUndoStack::indexChanged, dialog, invalidate);
        connect(m_timeline, &Timeline::currentCellChanged, dialog, invalidate);
        connect(m_timeline, &Timeline::selectionChanged, dialog, invalidate);
        if (auto* const play = m_actions->action(QStringLiteral("PlayToggle")))
            connect(play, &QAction::toggled, dialog, [invalidate, play] {
                if (play->isChecked())
                    invalidate();
            });
        auto const stillReady = [this, state, current, hidden, invalidate] {
            if (!state->stale && current() && !hidden() && exposurePatternsBlocker().isEmpty())
                return true;
            invalidate();
            return false;
        };
        connect(capture, &QPushButton::clicked, dialog, [capture, stillReady, document, picked, state, shelf, refresh] {
            if (!capture->isEnabled() || !stillReady())
                return;
            auto const fresh = document->captureExposurePattern(picked.id, picked.first, picked.last);
            if (fresh == state->selected && fresh.issue.isEmpty())
                shelf->pattern = fresh;
            refresh();
        });
        connect(remove, &QPushButton::clicked, dialog, [remove, stillReady, shelf, refresh] {
            if (remove->isEnabled() && stillReady()) {
                shelf->pattern = {};
                refresh();
            }
        });
        connect(stamp, &QPushButton::clicked, dialog, [dialog, stamp, stillReady, state] {
            if (stamp->isEnabled() && stillReady()) {
                state->applyRequested = true;
                dialog->accept();
            }
        });

        connect(dialog, &QObject::destroyed, this, [this, state, priorFocus, ownerWindow] {
            m_reviewingExposurePatterns = false;
            if (!state->restoreFocus || !priorFocus || !ownerWindow || priorFocus->window() != ownerWindow)
                return;
            QTimer::singleShot(0, priorFocus, [priorFocus, ownerWindow] {
                // Return only to the exact visible widget in this still-active application and owner.
                if (!priorFocus || !ownerWindow || !priorFocus->isVisible() || !priorFocus->isEnabled()
                    || priorFocus->window() != ownerWindow || QApplication::activeModalWidget()
                    || QApplication::applicationState() != Qt::ApplicationActive)
                    return;
                auto* const active = QApplication::activeWindow();
                if (active && active != ownerWindow)
                    return;
                if (!active)
                    ownerWindow->activateWindow();
                priorFocus->setFocus(Qt::OtherFocusReason);
            });
        });
        connect(dialog, &QDialog::finished, dialog, [dialog, state, stillReady, document, shelf, picked, report](int result) {
            state->restoreFocus = dialog->closedWhileActive();
            if (result != QDialog::Accepted || !state->applyRequested)
                return;
            if (!stillReady() || !document->stampExposurePattern(shelf->pattern, picked.id, picked.first, picked.last)) {
                report(tr("The scene or selection changed. No cells were stamped. Select the cells again."));
                return;
            }
            report(tr("Exposure pattern applied to the selected empty span. No artwork or keys were copied."));
        });
        refresh();
        table->setFocus(Qt::OtherFocusReason);
        dialog->resize(QSize(506, 350).boundedTo(host->screen()->availableGeometry().size() - QSize(24, 30)));
        dialog->show();
    });
    place();
}
