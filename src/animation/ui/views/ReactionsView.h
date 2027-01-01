// Eclipse - Reactions: what layers do by themselves when another layer changes, shown to the program by posing it.
#pragma once

#include "EclipseExport.h"
#include "model/scene/Scene.h"

#include <QWidget>

#include <optional>

class ActionManager;
class Document;
class ElidedLabel;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;
class Timeline;

class ECLIPSE_UI_API ReactionsView : public QWidget {
    Q_OBJECT

public:
    ReactionsView(Document* document, Timeline* timeline, ActionManager* actions, QWidget* parent = nullptr);
    bool recording() const { return m_recording.has_value(); }
    QSize sizeHint() const override { return QSize(300, 320); }

public slots:
    // On: what the current layer does from here on is what is reacted to.  Off: what was posed meanwhile is kept as the reaction.
    void onActionRecordReaction(bool on);
    void onActionCancelReaction();
    // The reaction picked in the list, or the one place of it that is.
    void onActionRemoveReaction();

signals:
    // A command asked for it while it is out of sight.
    void wanted();

private:
    struct Recording {
        Scene before;
        Reaction lead;          // the layer reacted to, what of it, and where that was
        int undoIndex = 0;
    };
    void refresh();
    void refreshList();
    void refreshState();
    // What can be reacted to, one entry for each bone the layer has.
    void refreshValues(int layer);
    // The reaction picked in the list (or one of its places), or nothing.
    QTreeWidgetItem const* picked() const;
    // How the picked one goes: read from it, and set on it.
    void refreshTiming();
    void setTiming();
    void pickReaction(Reaction const& lead);
    // The recording let go of, the scene left as it is.
    void drop(QString const& why);
    void say(QString const& text);
    // The layers posed since the recording began, but the one reacted to.
    QStringList posed() const;

    Document* m_document;
    Timeline* m_timeline;
    ActionManager* m_actions;
    ElidedLabel* m_source;
    QComboBox* m_value;
    QLabel* m_state;
    QPushButton* m_record;
    QPushButton* m_cancel;
    QPushButton* m_remove;
    QTreeWidget* m_list;
    QComboBox* m_ease;
    QSpinBox* m_lag;
    QSpinBox* m_swing;
    std::optional<Recording> m_recording;
    QString m_note;             // why the last recording came to nothing, until something else is done
    bool m_working = false;     // its own edits: nothing to check
};
