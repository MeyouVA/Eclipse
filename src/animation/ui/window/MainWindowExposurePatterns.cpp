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

#include <algorithm>
#include <memory>
#include <utility>

namespace {

struct Pick {
    QVector<int> layers, ids;
    int first = -1, last = -1, frame = -1;
    bool operator==(Pick const&) const = default;
};

struct PatternShelf {
    Document::SynchronizedExposurePattern pattern;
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
    Document::SynchronizedExposurePattern selected;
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

Document::SynchronizedExposurePattern readPattern(Document const& document, QVector<int> const& ids,
                                                  int first, int last, bool synchronized)
{
    if (synchronized)
        return document.captureSynchronizedExposurePattern(ids, first, last);
    auto row = document.captureExposurePattern(ids.front(), first, last);
    if (!row.issue.isEmpty())
        return {{}, {}, row.issue};
    return {{std::move(row)}, {}, {}};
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

void MainWindow::addExposurePatterns(ViewTitleBar& bar, bool withSync)
{
    auto* const host = qobject_cast<QDockWidget*>(bar.parentWidget());
    if (!host)
        return;
    auto* const button = new PatternsButton(&bar);
    auto const present = [this, button](bool synchronized) {
        auto const title = synchronized ? tr("Synchronized Exposure Patterns") : tr("Exposure Patterns");
        button->setObjectName(synchronized ? QStringLiteral("SynchronizedExposurePatterns") : QStringLiteral("ExposurePatterns"));
        button->setText(synchronized ? tr("Sync") : tr("Patterns"));
        button->setToolTip(title);
        button->setAccessibleName(title);
        button->setAccessibleDescription(synchronized
            ? tr("Capture a block on two to six drawing layers. Review and stamp it into empty cells on the same exact layers.")
            : tr("Capture held and blank Timeline cells, then stamp them into a separate empty span on the same drawing layer."));
    };
    present(false);
    button->setProperty("viewUtility", true);
    button->setFocusPolicy(Qt::TabFocus); // A pointer hit must not first accept or dismiss a pending field.
    button->setAutoRaise(true);
    button->setFixedHeight(20);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->hide();
    bar.setDockUtility(button);

    auto const single = std::make_shared<PatternShelf>();
    auto const sync = std::make_shared<PatternShelf>();
    auto const clear = [this, single, sync] {
        for (auto const& shelf : {single, sync}) {
            shelf->path = m_path;
            shelf->pattern = {};
            ++shelf->revision;
        }
    };
    clear();
    connect(m_document, &Document::resetDone, button, clear);
    connect(m_document, &Document::levelChanged, button, clear);
    connect(m_document, &Document::changed, button, [single, sync] { ++single->revision; ++sync->revision; });
    connect(this, &QWidget::windowTitleChanged, button, [this, single, clear] {
        if (single->path != m_path)
            clear();
    });

    auto const selection = [this, withSync] {
        int const at = m_timeline->currentLayer();
        auto const& scene = m_document->scene();
        if (at < 0 || at >= scene.layers.size() || scene.layers.at(at).kind != Layer::DrawingLayer
            || scene.layers.at(at).locked || !m_timeline->hasContiguousDrawingCellSpan())
            return Pick{};
        auto const layers = m_timeline->selectedLayers();
        if (layers.isEmpty() || layers.size() > Document::maxSynchronizedExposureLayers
            || (layers.size() == 1 && layers.front() != at) || (layers.size() > 1 && !withSync))
            return Pick{};
        QVector<int> ids;
        for (int index : layers) {
            if (index < 0 || index >= scene.layers.size() || scene.layers.at(index).kind != Layer::DrawingLayer
                || scene.layers.at(index).id <= 0)
                return Pick{};
            ids.push_back(scene.layers.at(index).id);
        }
        return Pick{layers, std::move(ids), m_timeline->selectionFirstFrame(), m_timeline->selectionLastFrame(),
                    m_timeline->currentFrame()};
    };
    auto const place = [selection, button, present, &bar] {
        auto const picked = selection();
        bool const show = !picked.ids.isEmpty();
        bool const synchronized = picked.ids.size() > 1;
        bool const changedMode = synchronized != (button->objectName() == QLatin1String("SynchronizedExposurePatterns"));
        if (changedMode)
            present(synchronized);
        if (changedMode || show == button->isHidden()) {
            button->setVisible(show);
            bar.refresh();
        }
    };
    connect(m_document, &Document::changed, button, place);
    connect(m_timeline, &Timeline::currentCellChanged, button, place);
    connect(m_timeline, &Timeline::selectionChanged, button, place);
    connect(button, &QToolButton::clicked, this, [this, button, host, single, sync, clear, selection] {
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
        Pick const picked = selection();
        if (picked.ids.isEmpty() || !m_timeline->hasTransformKeySpan() || !button->isVisible() || button->visibleRegion().isEmpty())
            return;
        bool const synchronized = picked.ids.size() > 1;
        if (synchronized != (button->objectName() == QLatin1String("SynchronizedExposurePatterns")))
            return;
        auto const shelf = synchronized ? sync : single;
        if (shelf->path != m_path)
            clear();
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
        dialog->setObjectName(synchronized ? QStringLiteral("SynchronizedExposurePatternsDialog") : QStringLiteral("ExposurePatternsDialog"));
        dialog->setWindowTitle(synchronized ? tr("Synchronized Exposure Patterns") : tr("Exposure Patterns"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowModality(Qt::ApplicationModal);
        auto const state = std::make_shared<ReviewState>();
        QString const staleMessage = tr("The scene, selection or active edit changed. Close this dialog and select the cells again.");
        auto* const layout = new QVBoxLayout(dialog);
        layout->addWidget(words(*dialog, synchronized
            ? tr("Capture one aligned block on two to six drawing layers for this scene session. Close and select the same layers "
                "over a separate, equally long empty span. Review the frames before applying. If any row is unsafe, none are changed.")
            : tr("Keep one timing pattern for this scene session. Capture selected Timeline cells, close this dialog, "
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
        table->setRootIsDecorated(synchronized);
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
            auto* const drawing = drawingWindowView();
            return std::any_of(picked.layers.cbegin(), picked.layers.cend(), [this, drawing](int layer) {
                return (m_canvas && m_canvas->hiddenInView(layer)) || (drawing && drawing->hiddenInView(layer));
            });
        };
        auto const refresh = [this, shelf, picked, document, current, source, table, feedback, capture, remove, stamp,
                              hidden, staleMessage, state, number, frames, synchronized] {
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
                feedback->setText(!blocked.isEmpty() ? blocked : synchronized
                    ? tr("Show all selected layers in Camera and Drawing before using the pattern.")
                    : tr("Show this layer in Camera and Drawing before using its pattern."));
                return;
            }
            bool const stored = !shelf->pattern.rows.isEmpty();
            state->selected = readPattern(*document, picked.ids, picked.first, picked.last, synchronized);
            capture->setText(stored ? tr("&Replace Capture") : tr("&Capture Cells"));
            capture->setEnabled(state->selected.issue.isEmpty() && (!stored || state->selected != shelf->pattern));
            remove->setEnabled(stored);
            auto const& shown = stored ? shelf->pattern : state->selected;
            auto const& scene = document->scene();
            QVector<int> ids;
            for (auto const& row : shown.rows)
                ids.push_back(row.layerId);
            bool const hasRows = !shown.rows.isEmpty();
            int const length = hasRows ? int(shown.rows.front().cells.size()) : 0;
            int const first = hasRows ? shown.rows.front().first : 0;
            int const end = first + length - 1;
            bool const sourceIdentified = hasRows && readPattern(*document, ids, first, end, synchronized) == shown;
            if (!hasRows) {
                literal(*source, tr("No pattern captured."));
            } else if (synchronized) {
                literal(*source, (stored ? tr("Captured %1 layers. Frames %2.") : tr("Selected %1 layers. Frames %2."))
                    .arg(number(int(shown.rows.size())), frames(first, end)));
            } else if (int const bank = scene.layerIndex(ids.front()); bank >= 0) {
                literal(*source, (stored ? tr("Captured on layer %1, ID %2: %3. Frames %4.")
                                        : tr("Selected on layer %1, ID %2: %3. Frames %4."))
                    .arg(number(bank + 1), number(ids.front()), scene.layers.at(bank).name, frames(first, end)));
            } else {
                literal(*source, tr("The captured drawing layer is no longer available."));
            }

            QString issue = state->selected.issue;
            if (stored)
                issue = synchronized ? document->synchronizedExposureStampIssue(shown, picked.ids, picked.first, picked.last)
                     : document->exposurePatternStampIssue(shown.rows.front(), picked.ids.front(), picked.first, picked.last);
            if (sourceIdentified) {
                bool const mapped = stored && picked.ids == ids && picked.last - picked.first + 1 == length;
                for (auto const& bank : shown.rows) {
                    int const index = scene.layerIndex(bank.layerId);
                    auto const& layer = scene.layers.at(index);
                    QTreeWidgetItem* root = nullptr;
                    if (synchronized) {
                        auto const label = tr("Layer %1, ID %2: %3").arg(number(index + 1), number(bank.layerId), layer.name);
                        root = new QTreeWidgetItem(table, {frames(first, end),
                            mapped ? frames(picked.first, picked.last) : QString(), label});
                        root->setToolTip(2, QStringLiteral("<span>%1</span>").arg(label.toHtmlEscaped()));
                    }
                    for (int i = 0; i < length;) {
                        int j = i + 1;
                        while (j < length && bank.cells.at(j) == bank.cells.at(i))
                            ++j;
                        int const drawing = layer.drawingAt(first + i);
                        QString item = tr("Blank");
                        if (drawing != Layer::kNoDrawing) {
                            auto const& variant = layer.drawings.at(drawing).set;
                            item = variant.isEmpty() ? tr("Drawing %1: %2").arg(number(drawing + 1), layer.drawingLabel(drawing))
                                : tr("Drawing %1: %2 (%3)").arg(number(drawing + 1), layer.drawingLabel(drawing), variant);
                        }
                        QStringList const data{frames(first + i, first + j - 1),
                            mapped ? frames(picked.first + i, picked.first + j - 1) : QString(), item};
                        auto* const row = root ? new QTreeWidgetItem(root, data) : new QTreeWidgetItem(table, data);
                        row->setToolTip(2, QStringLiteral("<span>%1</span>").arg(item.toHtmlEscaped()));
                        i = j;
                    }
                    if (root)
                        root->setExpanded(true);
                }
                table->scrollToTop();
            }
            if (stored && !sourceIdentified) {
                feedback->setText(synchronized && !issue.isEmpty() ? issue
                    : tr("The captured cells are no longer valid. Select the source and replace the capture."));
            } else if (!issue.isEmpty()) {
                feedback->setText(issue);
            } else if (!stored) {
                feedback->setText(tr("Capture this selection without changing the scene or clipboard."));
            } else {
                feedback->setText(synchronized
                    ? tr("Ready to stamp %1 cells on each of %2 layers in one step. No drawings, keys or frames are added.")
                        .arg(number(length), number(int(shown.rows.size())))
                    : tr("Ready to stamp %1 cells. Blank rows stay blank. No drawings, keys or frames are added.").arg(length));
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
        connect(capture, &QPushButton::clicked, dialog, [capture, stillReady, document, picked, state, shelf, refresh, synchronized] {
            if (!capture->isEnabled() || !stillReady())
                return;
            auto const fresh = readPattern(*document, picked.ids, picked.first, picked.last, synchronized);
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

        connect(dialog, &QObject::destroyed, this, [this, state, priorFocus, ownerWindow, synchronized] {
            m_reviewingExposurePatterns = false;
            // A stale multi-row choice can hide the title control; return to its own Timeline instead.
            bool const toTimeline = synchronized && state->stale && (!priorFocus || !priorFocus->isVisible());
            QPointer<QWidget> const target = toTimeline ? QPointer<QWidget>(m_timeline) : priorFocus;
            if (!state->restoreFocus || !target || !ownerWindow || target->window() != ownerWindow)
                return;
            QTimer::singleShot(0, target, [target, ownerWindow, main = QPointer<QWidget>(this), toTimeline] {
                if (!target || !ownerWindow || !target->isVisible() || !target->isEnabled()
                    || target->window() != ownerWindow || QApplication::activeModalWidget()
                    || QApplication::applicationState() != Qt::ApplicationActive)
                    return;
                auto* const active = QApplication::activeWindow();
                if (active && active != ownerWindow && !(toTimeline && active == main))
                    return;
                if (active != ownerWindow)
                    ownerWindow->activateWindow();
                target->setFocus(Qt::OtherFocusReason);
            });
        });
        connect(dialog, &QDialog::finished, dialog, [dialog, state, stillReady, document, shelf, picked, report, synchronized](int result) {
            state->restoreFocus = dialog->closedWhileActive();
            if (result != QDialog::Accepted || !state->applyRequested)
                return;
            auto const apply = [&] {
                return synchronized ? document->stampSynchronizedExposurePattern(shelf->pattern, picked.ids, picked.first, picked.last)
                    : document->stampExposurePattern(shelf->pattern.rows.front(), picked.ids.front(), picked.first, picked.last);
            };
            if (!stillReady() || shelf->pattern.rows.isEmpty() || !apply()) {
                report(tr("The scene or selection changed. No cells were stamped. Select the cells again."));
                return;
            }
            report(synchronized ? tr("Synchronized pattern applied to every selected layer. No artwork or keys were copied.")
                : tr("Exposure pattern applied to the selected empty span. No artwork or keys were copied."));
        });
        refresh();
        table->setFocus(Qt::OtherFocusReason);
        dialog->resize(QSize(506, 350).boundedTo(host->screen()->availableGeometry().size() - QSize(24, 30)));
        dialog->show();
    });
    place();
}
