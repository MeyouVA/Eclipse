#pragma once

#include "board/model/BoardContent.h"

#include <QWidget>

class QAction;
class BoardDocument;
class QLabel;
class QLineEdit;
class QListWidget;

class BoardLibrary : public QWidget {
    Q_OBJECT
public:
    explicit BoardLibrary(BoardDocument* document, QWidget* parent = nullptr);
    void setPanel(int shot, int panel, int layer);
    void selectLastItem();
    void guardProjectRemovalShortcut(QAction* action);

signals:
    void importRequested();

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    int selectedRow() const;
    void dismissItemMenu();
    void refreshItems();
    void rebuildResults(int fallback = -1, bool refreshPreview = false);
    void refreshSelection();
    void updateActions();
    void captureLayer();
    void placeItem();
    void renameItem();
    void removeItem();

    BoardDocument* m_document;
    QLineEdit* m_filter;
    QListWidget* m_list;
    QLabel* m_preview;
    QAction* m_import;
    QAction* m_capture;
    QAction* m_place;
    QAction* m_rename;
    QAction* m_remove;
    QVector<BoardLayer> m_items;
    QSize m_projectSize;
    QString m_selectionName;
    bool m_skipStaleContextRelease = false;
    int m_shot = -1;
    int m_panel = -1;
    int m_layer = -1;
};
