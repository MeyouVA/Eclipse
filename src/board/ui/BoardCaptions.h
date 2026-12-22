#pragma once

#include <QPointer>
#include <QWidget>
#include <QStringList>
#include <QVector>
#include <functional>

class BoardDocument;
class BoardPanelDurationSpinBox;
class BoardPanelNameEdit;
class QAction;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;

class QScrollArea;
class QFormLayout;
class QVBoxLayout;
class QToolBar;

class BoardCaptions : public QWidget {
    Q_OBJECT
public:
    explicit BoardCaptions(BoardDocument* document, QWidget* parent = nullptr);
    void showPanel(int shot, int panel);
    void refreshCaptionText();
    void commitFocusedPanelEdit();
    void setStandaloneDurationBlock(std::function<bool()> blocked);
    bool hasUncommittedPanelEdit() const;
    bool panelFieldHasFocus() const;
    bool hasCaptionPreedit() const;

    struct PendingPanelEdit {
        int shot;
        int panel;
        QWidget* editor;
        QLineEdit* line;
        QString text;
        int caret;
        int anchor;
        std::optional<int> frames;
    };
    std::optional<PendingPanelEdit> pendingPanelEdit() const;
    bool matchesPendingPanelEdit(PendingPanelEdit const& edit) const;
    void resumePanelEdit(PendingPanelEdit const& edit);
    void discardPanelEdit(PendingPanelEdit const& edit);
    void setCustomPanelNames(bool enabled);
    bool compactHeader() const;
    void setCompactHeader(bool compact);
    void setFindAction(QAction* action);
    void setSoundtrackActions(QList<QAction*> const& actions);
    void highlightMatch(QString const& field, int position, int length);
    void clearMatchHighlight();
    bool writingCaption() const { return m_writing; }
    void editFields(bool add);

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void rebuildFields(QStringList const& fields);
    void readCaptionText(bool changedOnly);
    void updatePanelLabel();
    void finishDurationEdit();
    void commitDuration();
    void commitPanelName();
    void storeText(QPlainTextEdit* editor, QString const& field);
    BoardDocument* m_document;
    QLineEdit* m_sceneField;
    BoardPanelNameEdit* m_panelField;
    BoardPanelDurationSpinBox* m_duration;
    std::function<bool()> m_blockStandaloneDuration;
    QScrollArea* m_scroll;
    QLabel* m_durationHint;
    QLabel* m_selectionInfo;
    QToolBar* m_soundtrack;
    QAction* m_findAction = nullptr;
    QPointer<QMenu> m_captionCommands;
    QString m_captionCommandsProject;
    QFormLayout* m_metadata = nullptr;
    QVBoxLayout* m_fieldsLayout;
    QStringList m_fields;
    QVector<QPlainTextEdit*> m_editors;
    QVector<QString> m_displayedCaptionText;
    QObject* m_editing = nullptr;
    quint64 m_session = 0;
    int m_shot = -1;
    int m_panel = -1;
    bool m_writing = false;
    bool m_customPanelNames = false;
};
