// Eclipse - the Drawing Substitution view: every drawing of the current layer as a small
// picture.  Clicking one shows it on the current frame in place of the drawing there -
// how a cut-out character changes hand, mouth or eye without redrawing.
#pragma once

#include "EclipseExport.h"

#include <QWidget>

#include <functional>

class Document;
class QLabel;
class QLineEdit;
class QListWidget;
class QSlider;
class QListWidgetItem;
class QToolButton;

class ECLIPSE_UI_API SubstitutionPanel : public QWidget {
    Q_OBJECT

public:
    explicit SubstitutionPanel(Document* document, QWidget* parent = nullptr);

    int count() const;
    // How big the pictures of the drawings are, as a percentage (50..250).
    void setThumbnailScale(int percent);
    int thumbnailScale() const;
    // The owning workspace may refuse a real change to this cell's exposure.
    void setExposureEditGuard(std::function<bool(int layer, int frame)> allowsEdit);

public slots:
    void setCurrentCell(int layer, int frame);

private:
    void rebuild();
    void filter();
    int drawingForReorder() const;
    void updateReorderButtons();

    Document* m_document;
    QListWidget* m_list;
    QLineEdit* m_search = nullptr;      // only the drawings whose name has what is typed
    QSlider* m_size = nullptr;          // how big the pictures are
    QLabel* m_name = nullptr;           // the layer they are the drawings of
    QToolButton* m_moveUp = nullptr;
    QToolButton* m_moveDown = nullptr;
    int m_layer = 0;
    int m_frame = 0;
    bool m_rebuilding = false;
    std::function<bool(int, int)> m_allowsExposureEdit;
};
