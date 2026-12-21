// Eclipse - frozen 8-bit Camera render comparison for one window and scene.
#pragma once

#include <QBrush>
#include <QImage>
#include <QString>
#include <QWidget>

#include <array>

class Scene;

struct WindowFrameComparison {
    struct Frame {
        QImage image;
        int number = 0;
    };

    std::array<Frame, 2> frames;
    QImage changedPixels;
    qsizetype changedCount = 0;
    int wipe = 50;
    bool changes = false;

    QSize size() const;
    bool hasPair() const;
    void discardMap();
    void clear();
    bool makeChangeMap();
};

namespace camera_frame_comparison {

QString captureProblem(Scene const& scene, int frame);
QImage captureFrame(Scene const& scene, int frame, QString& problem);

class Preview final : public QWidget {
public:
    Preview(WindowFrameComparison const& comparison, QWidget* parent);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    WindowFrameComparison const& m_comparison;
    QBrush m_checker;
};

} // namespace camera_frame_comparison
