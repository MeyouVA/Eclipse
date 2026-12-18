#pragma once

#include <QWidget>
#include <QStringList>
#include <QVector>

class BoardDocument;
class QAction;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QScrollArea;
class QFormLayout;
class QVBoxLayout;
class QToolBar;

class BoardCaptions : public QWidget {
    Q_OBJECT
public:
    explicit BoardCaptions(BoardDocument* document, QWidget* parent = nullptr);
    void showPanel(int shot, int panel);
    void commitFocusedPanelEdit();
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
    void updatePanelLabel();
    void commitDuration();
    void commitPanelName();
    void storeText(QPlainTextEdit* editor, QString const& field);
    BoardDocument* m_document;
    QLineEdit* m_sceneField;
    QLineEdit* m_panelField;
    QSpinBox* m_duration;
    QScrollArea* m_scroll;
    QLabel* m_durationHint;
    QLabel* m_selectionInfo;
    QToolBar* m_soundtrack;
    QAction* m_findAction = nullptr;
    QFormLayout* m_metadata = nullptr;
    QVBoxLayout* m_fieldsLayout;
    QStringList m_fields;
    QVector<QPlainTextEdit*> m_editors;
    QObject* m_editing = nullptr;
    quint64 m_session = 0;
    int m_shot = -1;
    int m_panel = -1;
    bool m_writing = false;
    bool m_customPanelNames = false;
};
