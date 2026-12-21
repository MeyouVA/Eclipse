// Eclipse - a reviewed, non-switching copy of an open local Animation scene.
#pragma once

#include <QString>
#include <QVector>
#include <memory>

class Scene;

namespace portable_scene {
class Plan {
public:
    struct Row {
        QString item;
        QString copy;
    };

    Plan(Scene const& scene, QString const& original);
    ~Plan();

    QString problem() const;
    QVector<Row> const& rows() const;
    QString selectParent(QString const& folder);
    QString publish(QString const& name);
    QString output() const;

private:
    struct Data;
    std::unique_ptr<Data> m_data;
};
}
