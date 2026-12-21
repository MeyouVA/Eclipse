// Eclipse - prepare an independent Animation scene from one closed Storyboard picture range.
#pragma once

#include <QSize>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>
#include <optional>

namespace storyboard_reference {

struct Frame {
    qint64 label = 0;
    int scene = 0;
    int panel = 0;
    int panelFrame = 0;
    bool dissolve = false;
};

struct Audio {
    enum class State { Source, Muted, OutsideClip, AfterSource };
    State state = State::Source;
    int rate = 0;
    int channels = 0;
    qint64 samples = 0;
    qint64 lead = 0;
    qint64 tail = 0;
};

struct Contents {
    QSize size;
    double fps = 0.0;
    QVector<Frame> frames;
    std::optional<Audio> audio;
};

enum class Result { Complete, Cancelled, Failed };
using Progress = std::function<bool(int done, int total, QString const& work)>;

class Plan {
public:
    Plan();
    ~Plan();
    Result verify(QString const& manifest, Progress const& progress, QString& issue);
    Contents const& contents() const;
    QString folderName() const;
    QString selectParent(QString const& parent, QString const& activeScene);
    Result publish(Progress const& progress, QString& issue);
    QString output() const;

private:
    struct Data;
    std::unique_ptr<Data> m_data;
};

} // namespace storyboard_reference