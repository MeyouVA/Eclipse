// Eclipse - the main window: scene marker list and ruler commands, and their text and colour editor.
#include "animation/ui/window/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <utility>

#include "actions/theme/AppSettings.h"
#include "model/document/Commands.h"
#include "animation/ui/panels/ColourEditor.h"
#include "animation/ui/timeline/Timeline.h"

namespace {

// The Timeline Marker dialog: false when it was cancelled.
bool markerDialog(QWidget* parent, Scene::Marker& marker, int frames, QString const& title)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("SceneMarkerDialog"));
    dialog.setWindowTitle(title);
    QFormLayout* const form = new QFormLayout(&dialog);
    QLineEdit* const name = new QLineEdit(marker.name, &dialog);
    name->setObjectName(QStringLiteral("MarkerName"));
    QSpinBox* const time = new QSpinBox(&dialog);
    time->setObjectName(QStringLiteral("MarkerTime"));
    time->setRange(1, frames);
    time->setValue(marker.frame + 1);
    QSpinBox* const duration = new QSpinBox(&dialog);
    duration->setObjectName(QStringLiteral("MarkerDuration"));
    duration->setRange(1, frames);
    duration->setValue(marker.length);
    duration->setSuffix(QObject::tr(" frames"));
    QColor colour = marker.color;
    QPushButton* const swatch = new QPushButton(&dialog);
    swatch->setObjectName(QStringLiteral("MarkerColour"));
    auto paint = [swatch, &colour] { swatch->setStyleSheet(QStringLiteral("background: %1; min-width: 60px;").arg(colour.name())); };
    paint();
    QObject::connect(swatch, &QPushButton::clicked, &dialog, [&] {
        QColor const picked = ColourEditor::getColour(colour, &dialog, QObject::tr("Marker Colour"));
        if (picked.isValid()) {
            colour = picked;
            paint();
        }
    });
    QPlainTextEdit* const note = new QPlainTextEdit(marker.note, &dialog);
    note->setObjectName(QStringLiteral("MarkerNote"));
    note->setMaximumHeight(90);
    form->addRow(QObject::tr("Name:"), name);
    form->addRow(QObject::tr("Time:"), time);
    form->addRow(QObject::tr("Duration:"), duration);
    form->addRow(QObject::tr("Colour:"), swatch);
    form->addRow(QObject::tr("Note:"), note);
    QDialogButtonBox* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    marker.name = name->text();
    marker.frame = time->value() - 1;
    marker.length = duration->value();
    marker.color = colour;
    marker.note = note->toPlainText();
    return true;
}


QString markerSpan(int frame, int length)
{
    qint64 const first = qint64(frame) + 1;
    if (length == 1)
        return MainWindow::tr("frame %1").arg(first);
    return MainWindow::tr("frames %1\u2013%2").arg(first).arg(qint64(frame) + length);
}

bool confirmMarkerReplacement(MainWindow* window, Scene::Marker const& marker, QVector<Scene::Marker> const& existing,
                              bool keepIdentical = false)
{
    constexpr int maxListed = 4;
    QStringList affected;
    int count = 0;
    bool identical = false;
    int const end = marker.frame + marker.length;
    for (Scene::Marker const& other : existing) {
        // The add command removes the whole existing marker for any shared frame.
        if (other.frame >= end || marker.frame >= qint64(other.frame) + other.length)
            continue;
        if (++count > maxListed)
            continue;
        if (count == 1 && keepIdentical)
            identical = other == marker;
        QString const name = other.name.simplified();
        QString const label = name.isEmpty() ? MainWindow::tr("Unnamed Scene Marker")
            : window->fontMetrics().elidedText(name, Qt::ElideRight, 240);
        affected << MainWindow::tr("\u2022 %1 (%2)").arg(label, markerSpan(other.frame, other.length));
    }
    if (count == 0)
        return true;
    // An exact repeat is a no-op only if no other affected marker would be removed.
    if (count == 1 && identical)
        return false;
    if (count > maxListed)
        affected << MainWindow::tr("and %1 more").arg(count - maxListed);

    QString const span = markerSpan(marker.frame, marker.length);
    QString const warning = count == 1
        ? MainWindow::tr("Creating a marker on %1 will remove this existing scene marker completely:").arg(span)
        : MainWindow::tr("Creating a marker on %1 will remove %2 existing scene markers completely:").arg(span).arg(count);
    QMessageBox confirmation(QMessageBox::Warning, MainWindow::tr("Replace Scene Markers?"), {}, QMessageBox::Cancel, window);
    confirmation.setObjectName(QStringLiteral("ReplaceSceneMarkersConfirmation"));
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setText(warning + QStringLiteral("\n\n") + affected.join(QLatin1Char('\n')));
    auto* const replace = confirmation.addButton(MainWindow::tr("Replace Markers"), QMessageBox::DestructiveRole);
    confirmation.setDefaultButton(QMessageBox::Cancel);
    confirmation.setEscapeButton(QMessageBox::Cancel);
    confirmation.exec();
    return confirmation.clickedButton() == replace;
}

class MarkerDialogTarget final : public QObject {
public:
    MarkerDialogTarget(Document* document, bool watch)
    {
        if (!watch)
            return;
        auto invalidate = [this] { m_changed = true; };
        connect(document, &Document::resetDone, this, invalidate);
        connect(document, &Document::levelChanged, this, invalidate);
        connect(document, &Document::changed, this, [this, document, before = document->scene().markers] {
            if (document->scene().markers != before)
                m_changed = true;
        });
    }

    bool changed() const { return m_changed; }

private:
    bool m_changed = false;
};

int editMarkerAt(MainWindow* window, Document* document, int index, bool selectedInList)
{
    Scene const& scene = document->scene();
    if (index < 0 || index >= scene.markers.size())
        return -1;
    Scene::Marker marker = scene.markers[index];
    MarkerDialogTarget target(document, selectedInList);
    if (!markerDialog(window, marker, scene.frameCount(), MainWindow::tr("Edit Scene Marker")))
        return -1;
    if (target.changed()) {
        window->statusBar()->showMessage(MainWindow::tr("The scene changed. Select the marker again."), 4000);
        return -1;
    }
    if (!document->setMarker(index, marker)) {
        QMessageBox::warning(window, MainWindow::tr("Edit Scene Marker"),
                             MainWindow::tr("Cannot move timeline marker.\nTwo markers cannot have the same start frame."));
        return -1;
    }
    settings().setValue(QStringLiteral("timeline/lastMarkerColour"), marker.color.name());
    // The time may have changed the model order, but the new start is unique.
    for (int i = 0; i < scene.markers.size(); ++i)
        if (scene.markers[i].frame == marker.frame)
            return i;
    return -1;
}

bool noteMarkerAt(MainWindow* window, Document* document, int index, bool selectedInList)
{
    Scene const& scene = document->scene();
    if (index < 0 || index >= scene.markers.size()) {
        window->statusBar()->showMessage(MainWindow::tr("There is no scene marker on this frame."), 4000);
        return false;
    }
    Scene::Marker const before = scene.markers[index];
    MarkerDialogTarget target(document, selectedInList);
    bool ok = false;
    QString const note = QInputDialog::getMultiLineText(window, MainWindow::tr("Scene Marker Note"),
        MainWindow::tr("Note for \"%1\":").arg(before.name), before.note, &ok);
    if (!ok)
        return false;
    if (target.changed()) {
        window->statusBar()->showMessage(MainWindow::tr("The scene changed. Select the marker again."), 4000);
        return false;
    }
    return document->setMarkerNote(index, note);
}

class SceneMarkerRows final : public QTreeWidget {
public:
    SceneMarkerRows(Document* document, Timeline* timeline, QWidget* parent)
        : QTreeWidget(parent), m_document(document), m_timeline(timeline)
    {
        setObjectName(QStringLiteral("SceneMarkers"));
        setRootIsDecorated(false);
        setHeaderLabels({MainWindow::tr("Name"), MainWindow::tr("Start"), MainWindow::tr("Length"), MainWindow::tr("Note")});
        connect(this, &QTreeWidget::itemSelectionChanged, this, [this] { rememberChoice(selectedMarker()); });
        auto goToMarker = [this](QTreeWidgetItem* item) {
            int const index = markerIndex(item);
            if (index < 0 || m_markers != m_document->scene().markers)
                return;
            rememberChoice(index);
            m_timeline->setCurrentFrame(m_markers[index].frame);
        };
        connect(this, &QTreeWidget::itemClicked, this, goToMarker);
        connect(this, &QTreeWidget::itemActivated, this, goToMarker);
        connect(document, &Document::changed, this, [this] { refresh(); });
        connect(document, &Document::resetDone, this, [this] { followPlayhead(); });
        connect(document, &Document::levelChanged, this, [this] { followPlayhead(); });
        connect(timeline, &Timeline::currentCellChanged, this, [this](int, int) {
            if (!m_explicit)
                refresh();
        });
        connect(document->undoStack(), &QUndoStack::indexChanged, this, [this](int position) { followUndo(position); });
        refresh();
    }

    void filter(QString const& text)
    {
        QString const wanted = text.trimmed();
        if (wanted == m_filter)
            return;
        m_filter = wanted;
        refresh(true);
    }

    void setMarkerButtons(QList<QPushButton*> buttons)
    {
        m_buttons = std::move(buttons);
        updateButtons();
    }

    template<class Change> void changeSelected(Change change)
    {
        int const index = selectedMarker();
        if (index < 0)
            return;
        Markers const before = m_markers;
        std::optional<int> const afterIndex = change(index);
        if (!afterIndex || before == m_markers)
            return;
        m_explicit = true;
        m_index = *afterIndex;
        auto* const undo = m_document->undoStack();
        int const position = undo->index() - 1;
        // Preserve selection on either side of this exact command, including a row restored by Undo.
        m_last = {before, m_markers, index, m_index, position, position >= 0 ? undo->command(position) : nullptr};
        showSelection();
    }

private:
    using Markers = QVector<Scene::Marker>;
    static constexpr int kMarkerIndex = Qt::UserRole + 1;

    int markerIndex(QTreeWidgetItem const* item) const
    {
        if (!item)
            return -1;
        bool valid = false;
        int const index = item->data(0, kMarkerIndex).toInt(&valid);
        return valid && index >= 0 && m_rows.value(index) == item ? index : -1;
    }

    int selectedMarker() const
    {
        auto const selected = selectedItems();
        if (selected.size() != 1 || m_markers != m_document->scene().markers)
            return -1;
        return markerIndex(selected.front());
    }

    void rememberChoice(int index)
    {
        if (!m_explicit || index != m_index)
            m_last = {};
        m_explicit = true;
        m_index = index;
        updateButtons();
    }

    void followPlayhead()
    {
        m_explicit = false;
        m_index = -1;
        m_last = {};
        refresh();
    }

    int onlyMarkerAtPlayhead() const
    {
        int const frame = m_timeline->currentFrame();
        int index = -1;
        for (int i = 0; i < m_markers.size(); ++i) {
            Scene::Marker const& m = m_markers[i];
            if (frame < m.frame || frame - m.frame >= m.length)
                continue;
            if (index >= 0)
                return -1; // With no chosen row, do not guess between overlapping markers.
            index = i;
        }
        return index;
    }

    void refresh(bool filterChanged = false)
    {
        Markers const& current = m_document->scene().markers;
        bool const changed = current != m_markers;
        if (changed) {
            if (m_explicit && m_index >= 0) {
                // Other commands may insert, remove or replace marks. Keep only an unambiguous full match.
                Scene::Marker const& old = m_markers[m_index];
                int const position = int(current.indexOf(old));
                m_index = position >= 0 && m_markers.count(old) == 1 && current.lastIndexOf(old) == position ? position : -1;
            }
            m_markers = current;
        }
        if (!m_explicit)
            m_index = onlyMarkerAtPlayhead();
        if (changed || filterChanged) {
            QSignalBlocker const block(this);
            clear();
            m_rows.fill(nullptr, m_markers.size());
            for (int i = 0; i < m_markers.size(); ++i) {
                Scene::Marker const& m = m_markers[i];
                if (!m_filter.isEmpty() && !m.name.contains(m_filter, Qt::CaseInsensitive) && !m.note.contains(m_filter, Qt::CaseInsensitive))
                    continue;
                auto* const item = new QTreeWidgetItem(this, {m.name, QString::number(m.frame + 1), QString::number(m.length),
                    QString(m.note).replace(QChar(0x0a), QChar(0x20))});
                item->setToolTip(3, m.note);
                QPixmap swatch(12, 12);
                swatch.fill(m.color);
                item->setIcon(0, QIcon(swatch));
                item->setData(0, Qt::UserRole, m.frame);
                item->setData(0, kMarkerIndex, i);
                m_rows[i] = item;
            }
        }
        showSelection();
    }

    void followUndo(int position)
    {
        auto* const undo = m_document->undoStack();
        if (!m_explicit || !m_last.command)
            return;
        if (m_last.position >= undo->count() || undo->command(m_last.position) != m_last.command) {
            m_last = {};
            return;
        }
        if (position == m_last.position && m_last.before == m_markers)
            m_index = m_last.beforeIndex;
        else if (position == m_last.position + 1 && m_last.after == m_markers)
            m_index = m_last.afterIndex;
        else
            return;
        showSelection();
    }

    void showSelection()
    {
        QSignalBlocker const block(this);
        QTreeWidgetItem* const item = m_rows.value(m_index);
        if (!item)
            clearSelection();
        if (currentItem() != item || (item && !item->isSelected()))
            setCurrentItem(item);
        updateButtons();
    }

    void updateButtons()
    {
        bool const available = selectedMarker() >= 0;
        for (QPushButton* button : std::as_const(m_buttons))
            button->setEnabled(available);
    }

    Document* const m_document;
    Timeline* const m_timeline;
    QString m_filter;
    Markers m_markers;
    QVector<QTreeWidgetItem*> m_rows;   // Indexed by document position, not the displayed order.
    QList<QPushButton*> m_buttons;
    int m_index = -1;
    bool m_explicit = false;
    struct {
        Markers before, after;
        int beforeIndex = -1, afterIndex = -1, position = -1;
        QUndoCommand const* command = nullptr;  // Compared with the live stack, never dereferenced.
    } m_last;
};

}  // namespace

void MainWindow::onActionCreateSceneMarker()
{
    // Over the frames selected in the Timeline, in the colour used last.
    Scene const& scene = m_document->scene();
    Scene::Marker marker;
    marker.frame = m_timeline->selectionFirstFrame();
    marker.length = m_timeline->selectionLastFrame() - m_timeline->selectionFirstFrame() + 1;
    marker.color = QColor(settings().value(QStringLiteral("timeline/lastMarkerColour"), marker.color.name()).toString());
    MarkerDialogTarget target(m_document, true);
    if (!markerDialog(this, marker, scene.frameCount(), tr("Create Scene Marker")))
        return;
    auto changed = [this] { statusBar()->showMessage(tr("The scene changed. Try creating the marker again."), 4000); };
    if (target.changed()) {
        changed();
        return;
    }
    // Confirm the exact span the add command will commit, including any clipping at scene end.
    marker.frame = std::clamp(marker.frame, 0, scene.frameCount() - 1);
    marker.length = std::clamp(marker.length, 1, scene.frameCount() - marker.frame);
    for (Scene::Marker const& other : scene.markers)
        if (other.frame == marker.frame) {
            QMessageBox::warning(this, tr("Create Scene Marker"), tr("A scene marker already exists at this frame."));
            return;
        }
    if (!confirmMarkerReplacement(this, marker, scene.markers))
        return;
    if (target.changed() || scene.frameCount() < marker.frame + marker.length) {
        changed();
        return;
    }
    settings().setValue(QStringLiteral("timeline/lastMarkerColour"), marker.color.name());
    m_document->beginMacro(tr("Create Scene Marker"));
    int const at = m_document->addMarker(marker.frame, marker.length, marker.name, marker.color);
    if (!marker.note.isEmpty())
        m_document->setMarkerNote(at, marker.note);
    m_document->endMacro();
}

void MainWindow::onActionMarkCurrentFrame()
{
    Scene const& scene = m_document->scene();
    int const current = frame();
    if (current < 0 || current >= scene.frameCount())
        return;
    Scene::Marker const marker{current, 1, tr("Frame %1").arg(current + 1), QColor(240, 200, 60), {}};
    MarkerDialogTarget target(m_document, true);
    if (!confirmMarkerReplacement(this, marker, scene.markers, true))
        return;
    if (target.changed() || frame() != current || current >= scene.frameCount()) {
        statusBar()->showMessage(tr("The scene or current frame changed. Try marking the frame again."), 4000);
        return;
    }
    m_document->addMarker(marker.frame, marker.length, marker.name, marker.color);
}

void MainWindow::onActionEditSceneMarker()
{
    editMarkerAt(this, m_document, m_document->scene().markerAt(frame()), false);
}

void MainWindow::onActionSceneMarkerNote()
{
    noteMarkerAt(this, m_document, m_document->scene().markerAt(frame()), false);
}

// Scene Markers: click or activate a row to go to its start frame.
QWidget* MainWindow::createSceneMarkersView()
{
    QWidget* const markersView = new QWidget(this);
    auto* const markers = new SceneMarkerRows(m_document, m_timeline, markersView);
    // Over the list: only the markers whose name or note has the words typed.
    QLineEdit* const search = new QLineEdit(markersView);
    search->setObjectName(QStringLiteral("MarkerSearch"));
    search->setPlaceholderText(tr("Search in names and notes"));
    search->setClearButtonEnabled(true);
    connect(search, &QLineEdit::textChanged, markers, &SceneMarkerRows::filter);

    QVBoxLayout* const column = new QVBoxLayout(markersView);
    column->setContentsMargins(4, 4, 4, 4);
    column->addWidget(search);
    column->addWidget(markers, 1);
    QHBoxLayout* const row = new QHBoxLayout;
    auto button = [&](QString const& text, char const* name, auto action) {
        QPushButton* const b = new QPushButton(text, markersView);
        b->setObjectName(QLatin1String(name));
        connect(b, &QPushButton::clicked, this, action);
        row->addWidget(b);
        return b;
    };
    button(tr("Add..."), "MarkerAdd", &MainWindow::onActionCreateSceneMarker);
    button(tr("Mark Current Frame"), "MarkerCurrentFrame", &MainWindow::onActionMarkCurrentFrame);
    auto markerButton = [&](QString const& text, char const* name, auto change) {
        return button(text, name, [markers, change] { markers->changeSelected(change); });
    };
    auto* const edit = markerButton(tr("Edit..."), "MarkerEdit", [this](int index) -> std::optional<int> {
        if (int const after = editMarkerAt(this, m_document, index, true); after >= 0)
            return after;
        return std::nullopt;
    });
    auto* const note = markerButton(tr("Note..."), "MarkerNote", [this](int index) -> std::optional<int> {
        if (noteMarkerAt(this, m_document, index, true))
            return index;
        return std::nullopt;
    });
    auto* const remove = markerButton(tr("Delete"), "MarkerDelete", [this](int index) -> std::optional<int> {
        m_document->removeMarker(index);
        return -1;
    });
    markers->setMarkerButtons({edit, note, remove});
    row->addStretch();
    column->addLayout(row);
    return markersView;
}
