// Eclipse - preview and reuse a temporary local pose on the same exact rig.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/timeline/Timeline.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

struct WindowRigPoseShelf {
    struct Item {
        QString name;
        Document::RigPoseCapture pose;
    };
    QString path;
    QByteArray layout;
    QVector<Item> poses;
};

namespace {

constexpr qsizetype maxSavedPoses = 20;

QLabel* plain(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString literal(QString const& text)
{
    return QStringLiteral("<span>%1</span>").arg(text.toHtmlEscaped());
}

} // namespace

void MainWindow::onActionRigPoseShelf()
{
    if (QApplication::activeModalWidget())
        return;
    auto const notice = [this](QString const& text) { statusBar()->showMessage(text, 6500); };
    auto const unavailable = [this]() -> QString {
        if (m_playTimer.isActive())
            return tr("Pause playback before working with Rig Poses.");
        if (m_dbReadOnly)
            return tr("This scene is open to look at. Its transform keys were not changed.");
        if (!m_dbScene.isEmpty() || editingTemplate() || m_document->insideSymbol())
            return tr("Use Rig Poses in a standalone Animation scene.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it.");
        if (m_canvas->planeInputActive() || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before working with Rig Poses.");
        return {};
    };
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }

    auto* const document = m_document;
    auto const selection = [this, document] {
        QVector<int> ids;
        if (m_document != document || !m_timeline->isVisible() || m_timeline->visibleRegion().isEmpty()
            || !m_timeline->hasTransformKeySpan() || m_timeline->selectionFirstFrame() != m_timeline->selectionLastFrame())
            return ids;
        auto const& layers = document->scene().layers;
        for (int i : m_timeline->selectedLayers()) {
            if (i < 0 || i >= layers.size())
                return QVector<int>();
            ids.append(layers[i].id);
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    };
    QVector<int> const pegIds = selection();
    int const frame = m_timeline->currentFrame();
    QString const path = m_path;
    if (pegIds.isEmpty()) {
        notice(tr("Select the rig's main peg rows on one Timeline frame."));
        return;
    }

    if (!m_rigPoseShelf) {
        m_rigPoseShelf = std::make_shared<WindowRigPoseShelf>();
        auto const clear = [this] {
            m_rigPoseShelf->poses.clear();
            m_rigPoseShelf->layout.clear();
        };
        connect(document, &Document::resetDone, this, clear);
        connect(document, &Document::levelChanged, this, clear);
        connect(document, &Document::changed, this, [this, document, clear] {
            if (!m_rigPoseShelf->poses.isEmpty() && (m_rigPoseShelf->path != m_path || m_rigPoseShelf->layout != document->rigPoseLayout()))
                clear(); // Undoing a deleted peg must not revive a stale capture.
        });
    }
    auto const shelf = m_rigPoseShelf;
    QByteArray const layoutToken = document->rigPoseLayout();
    if (shelf->path != path || shelf->layout != layoutToken) {
        shelf->poses.clear();
        shelf->path = path;
        shelf->layout = layoutToken;
    }
    auto const captured = document->captureRigPose(pegIds, frame);
    if (!captured.issue.isEmpty() && shelf->poses.isEmpty()) {
        notice(captured.issue);
        return;
    }

    QDialog dialog(m_timeline->window());
    dialog.setObjectName(QStringLiteral("TimelineRigPosesDialog"));
    dialog.setWindowTitle(tr("Rig Poses"));
    auto* const column = new QVBoxLayout(&dialog);
    auto* const instructions = plain(tr("Keep local X, Y and rotation from one connected peg branch for this window session. "
                                        "Choose a saved pose to preview it on the same pegs at the selected Timeline frame."), &dialog);
    column->addWidget(instructions);
    QLocale const numbers;
    auto const number = [&](int raw) { return numbers.toString(raw + 1); };
    auto* const target = plain(tr("Target scene frame: %1").arg(number(frame)), &dialog);
    target->setObjectName(QStringLiteral("RigPoseTargetFrame"));
    column->addWidget(target);

    auto* const controls = new QFormLayout;
    auto* const captureRow = new QHBoxLayout;
    auto* const name = new QLineEdit(&dialog);
    name->setObjectName(QStringLiteral("RigPoseName"));
    name->setAccessibleName(tr("Name of new rig pose"));
    name->setPlaceholderText(tr("e.g. Step contact"));
    name->setMaxLength(72);
    name->setMinimumWidth(0);
    auto* const capture = new QPushButton(tr("Capture Pose"), &dialog);
    capture->setObjectName(QStringLiteral("RigPoseCapture"));
    capture->setAutoDefault(false);
    captureRow->addWidget(name, 1);
    captureRow->addWidget(capture);
    controls->addRow(tr("New pose:"), captureRow);

    auto* const chooseRow = new QHBoxLayout;
    auto* const choice = new QComboBox(&dialog);
    choice->setObjectName(QStringLiteral("RigPoseChoice"));
    choice->setAccessibleName(tr("Saved poses in this window"));
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->setMinimumContentsLength(14);
    auto* const remove = new QPushButton(tr("Remove Pose"), &dialog);
    remove->setObjectName(QStringLiteral("RigPoseRemove"));
    remove->setAutoDefault(false);
    remove->setToolTip(tr("Remove this session pose only. It does not change the scene or any keys."));
    chooseRow->addWidget(choice, 1);
    chooseRow->addWidget(remove);
    controls->addRow(tr("Saved pose:"), chooseRow);
    column->addLayout(controls);

    auto* const preview = new QTreeWidget(&dialog);
    preview->setObjectName(QStringLiteral("RigPosePreview"));
    preview->setAccessibleName(tr("Current and saved local peg values"));
    preview->setRootIsDecorated(false);
    preview->setUniformRowHeights(true);
    preview->setMinimumSize(0, 70);
    preview->setHeaderLabels({tr("Peg"), tr("Channel"), tr("At this frame"), tr("Saved pose")});
    preview->header()->setStretchLastSection(false);
    preview->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < 4; ++i)
        preview->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    column->addWidget(preview, 1);
    auto* const scope = plain({}, &dialog);
    scope->setObjectName(QStringLiteral("RigPoseScope"));
    column->addWidget(scope);
    auto* const status = plain({}, &dialog);
    status->setObjectName(QStringLiteral("RigPoseStatus"));
    column->addWidget(status);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Pose"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("RigPoseApply"));
    apply->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    column->addWidget(buttons);
    connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool stale = false;
    Document::RigPoseReview review;
    QString const staleText = tr("The scene or Timeline selection changed. Close this dialog and select the rig again.");
    auto const count = [&] { return shelf->poses.size(); };
    auto const selected = [&] { return !stale && choice->currentIndex() > 0 && choice->currentIndex() <= count() ? choice->currentIndex() - 1 : -1; };
    auto const duplicate = [&] {
        QString const word = name->text().trimmed();
        return std::any_of(shelf->poses.cbegin(), shelf->poses.cend(), [&](auto const& pose) {
            return pose.name.compare(word, Qt::CaseInsensitive) == 0;
        });
    };
    QString flash;
    auto const updateControls = [&] {
        if (stale) {
            capture->setEnabled(false);
            remove->setEnabled(false);
            apply->setEnabled(false);
            status->setText(staleText);
            return;
        }
        QString const word = name->text().trimmed();
        bool const sameName = !word.isEmpty() && duplicate();
        bool const full = count() >= maxSavedPoses;
        capture->setEnabled(captured.issue.isEmpty() && !word.isEmpty() && !sameName && !full);
        remove->setEnabled(selected() >= 0);
        apply->setEnabled(selected() >= 0 && review.issue.isEmpty() && review.changes > 0);
        QString reason;
        if (selected() >= 0)
            reason = review.issue.isEmpty()
                ? tr("Ready to key %1 channel(s) in one Undo. Nearby in-betweens can change.")
                    .arg(numbers.toString(review.changes)) : review.issue;
        else
            reason = captured.issue.isEmpty()
                ? tr("Name and capture this frame, or choose a saved pose.") : captured.issue;
        if (sameName)
            reason = tr("That pose name is already in this window. Choose a different name.");
        else if (full && !word.isEmpty())
            reason = tr("Remove a saved pose before capturing another.");
        if (!flash.isEmpty())
            reason = flash + QLatin1Char(' ') + reason;
        status->setText(reason);
    };
    auto const rebuild = [&] {
        review = {};
        preview->clear();
        if (int const index = selected(); index >= 0) {
            auto const& saved = shelf->poses[index];
            choice->setToolTip(literal(saved.name));
            review = document->reviewRigPose(saved.pose, pegIds, frame);
            scope->setText(tr("Captured at scene frame %1. Only X, Y and rotation are keyed. Artwork, pivots, scale and exposure timing stay as they are.")
                               .arg(number(saved.pose.frame)));
        } else {
            choice->setToolTip({});
            scope->setText(tr("Nothing is saved to the scene by Capture Pose. Only Apply Pose edits keys."));
        }
        QFont emphasis = preview->font();
        emphasis.setBold(true);
        auto const value = [&](double v) { return numbers.toString(v, 'g', QLocale::FloatingPointShortest); };
        for (auto const& peg : std::as_const(review.pegs)) {
            auto const row = [&](int part, QString const& channel, double current, double proposed) {
                QString const saved = value(proposed);
                auto* const entry = new QTreeWidgetItem(preview, {peg.label, channel, value(current), saved});
                entry->setToolTip(0, literal(peg.label));
                if (peg.changes & part)
                    entry->setFont(3, emphasis);
                if (peg.conflicts & part) {
                    entry->setText(3, tr("%1 (already keyed)").arg(saved));
                    entry->setToolTip(3, tr("This frame already has a different key for this channel."));
                }
            };
            row(Keyframe::PartX, tr("Local X"), peg.current.x, peg.proposed.x);
            row(Keyframe::PartY, tr("Local Y"), peg.current.y, peg.proposed.y);
            row(Keyframe::PartAngle, tr("Rotation (deg)"), peg.current.rotation, peg.proposed.rotation);
        }
        updateControls();
    };
    auto const refreshChoice = [&](int index) {
        {
            QSignalBlocker const block(choice);
            choice->clear();
            choice->addItem(tr("Choose a saved pose"));
            for (auto const& saved : std::as_const(shelf->poses))
                choice->addItem(saved.name);
            choice->setCurrentIndex(index);
        }
        rebuild();
    };
    auto const invalidate = [&] {
        stale = true;
        preview->clear();
        choice->setEnabled(false);
        name->setEnabled(false);
        updateControls();
    };
    connect(name, &QLineEdit::textChanged, &dialog, [&] { flash.clear(); updateControls(); });
    connect(choice, &QComboBox::currentIndexChanged, &dialog, [&] { flash.clear(); rebuild(); });
    connect(capture, &QPushButton::clicked, &dialog, [&] {
        if (!capture->isEnabled() || stale || !unavailable().isEmpty() || selection() != pegIds || m_timeline->currentFrame() != frame)
            return;
        shelf->poses.append({name->text().trimmed(), captured});
        name->clear();
        flash = tr("Pose captured for this window.");
        refreshChoice(int(count()));
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (int const index = selected(); index >= 0) {
            shelf->poses.removeAt(index);
            flash = tr("Session pose removed.");
            refreshChoice(0);
        }
    });
    connect(document, &Document::changed, &dialog, invalidate);
    connect(document, &Document::resetDone, &dialog, invalidate);
    connect(document, &Document::levelChanged, &dialog, invalidate);
    connect(m_timeline, &Timeline::selectionChanged, &dialog, [&] {
        if (selection() != pegIds || m_timeline->currentFrame() != frame)
            invalidate();
    });
    connect(m_timeline, &Timeline::currentCellChanged, &dialog, [&] {
        if (selection() != pegIds || m_timeline->currentFrame() != frame)
            invalidate();
    });
    refreshChoice(0);
    dialog.resize(QSize(575, 435).boundedTo(dialog.parentWidget()->screen()->availableGeometry().size() - QSize(24, 32)));
    if (shelf->poses.isEmpty())
        name->setFocus();
    else
        choice->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    int const index = selected();
    if (stale || document != m_document || m_path != path || m_timeline->currentFrame() != frame || selection() != pegIds || index < 0) {
        notice(staleText);
        return;
    }
    if (QString const why = unavailable(); !why.isEmpty()) {
        notice(why);
        return;
    }
    auto const saved = shelf->poses[index].pose;
    if (document->applyRigPose(saved, pegIds, frame))
        notice(tr("Rig pose applied. Drawings, exposures and scene length were not changed."));
    else
        notice(tr("The pose was not applied. Review the exact peg selection and target keys again."));
}
