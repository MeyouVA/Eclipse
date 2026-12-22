// Eclipse - silent timing audition using retained static storyboard pictures.
#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <functional>

class BoardDocument;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

class BoardTimingAudition final : public QWidget {
public:
    explicit BoardTimingAudition(QWidget* parent);
    bool begin(BoardDocument const& document, int shot, int first, int start, QVector<int> const& original,
               QVector<int> const& proposed, std::function<bool()> current, QString& issue);
    void clear();
    void focusFrame();

private:
    class Picture;
    bool live();
    bool showFrame(int index);
    void pause(QString const& status = {});
    void advance();

    QComboBox* m_mode;
    Picture* m_picture;
    QLabel* m_position;
    QLabel* m_state;
    QSlider* m_slider;
    QPushButton* m_play;
    QTimer m_tick;
    QElapsedTimer m_clock;
    std::function<bool()> m_current;
    QVector<QImage> m_frames;
    QVector<int> m_original, m_proposed; // Relative, exclusive boundaries.
    int m_shot = 0, m_first = 0, m_start = 0, m_offset = 0;
    int m_at = 0, m_playFrom = 0, m_visiblePanel = -1;
    double m_fps = 24.0;
};
