#pragma once

#include <QListView>
#include <QPersistentModelIndex>

class BoardDocument;
class BoardThumbnailModel;
class QWheelEvent;

class BoardThumbnails : public QListView {
    Q_OBJECT
public:
    explicit BoardThumbnails(BoardDocument* document, QWidget* parent = nullptr);
    void rebuild();
    void refreshAll();
    void setVertical(bool vertical);
    void setOverview(bool overview);
    void selectPanel(int shot, int panel);
    void refreshPanel(int shot, int panel);
    QPair<int, int> panelAddress(QModelIndex const& index) const;

signals:
    void panelContextRequested(int shot, int panel, QPersistentModelIndex const& target, QPoint const& anchor);
    void panelSelected(int shot, int panel);
    void panelDropped(int sourceShot, int sourcePanel, int targetShot, int targetPanel, bool after, bool wholeScene);

protected:
    bool viewportEvent(QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void startDrag(Qt::DropActions actions) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    bool panPixelWheel(QWheelEvent* event);
    void requestContext(QModelIndex const& index, QPoint const& anchor);
    void requestKeyboardContext();
    bool acceptsDrag(QDropEvent const* event) const;
    BoardThumbnailModel* m_panels;
    QPersistentModelIndex m_dragSource;
    bool m_overview = false;
    bool m_pixelWheelGesture = false;
};
