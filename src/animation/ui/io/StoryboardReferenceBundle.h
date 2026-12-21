// Eclipse - prepare an independent Animation scene from one closed Storyboard picture range.
#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QVector>

#include <array>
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
    bool operator==(Frame const&) const = default;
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

// Read-only comparison with checked native handles to both closed inputs. No WAV file is opened.
class Comparison {
public:
    Comparison();
    ~Comparison();
    Result scan(std::array<QString, 2> const& manifests, Progress const& progress, QString& issue);
    Contents const& contents() const;
    QVector<qint64> const& changedPixels() const;
    std::array<QImage, 2> pictures(int row, QString& issue) const;
    // An independently authored match to A is required at every local frame. Non-null outputs
    // are the original decoded B pictures for changed frames only, never a scaled wipe.
    Result scanUpdate(std::array<QString, 2> const& manifests, QSize size, double fps, QVector<QImage> const& stored,
                      QVector<QImage>& replacements, Progress const& progress, QString& issue);
    Result validateUpdateSources(Progress const& progress, QString& issue) const;

private:
    struct Data;
    std::unique_ptr<Data> m_data;
};

} // namespace storyboard_reference