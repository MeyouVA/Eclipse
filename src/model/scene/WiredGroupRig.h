#pragma once

#include "model/scene/Scene.h"
#include <optional>

class ECLIPSE_MODEL_API WiredGroupRig {
public:
    static std::optional<WiredGroupRig> capture(Scene const& source, int group, QString* error);
    static std::optional<WiredGroupRig> load(QString const& path, QString* error);
    bool save(QString const& path, QString* error) const;

    QString name() const { return m_piece.graph.node(m_group)->name; }
    int frames() const { return m_piece.frameCount(); }
    qsizetype layers() const { return m_piece.layers.size(); }
    qsizetype cables() const { return m_piece.graph.cables.size(); }
    int omittedOutputs() const { return m_omittedOutputs; }

    // Return the exact new root graph ID; leave the supplied scene untouched on refusal.
    int prepareInsertion(Scene const& target, int frame, Scene& prepared, QString* error) const;

private:
    WiredGroupRig() = default;
    static std::optional<WiredGroupRig> decode(QJsonObject const& data, QString* error);

    static constexpr int maxFrames = 10000;
    static constexpr int maxLayers = 96;
    static constexpr int maxNodes = 256;
    static constexpr int maxCables = 768;
    static constexpr int maxPorts = 32;
    static constexpr int maxFileId = 1000000;
    static constexpr qsizetype maxBytes = 16 * 1024 * 1024;

    Scene m_piece;
    int m_group = 0;
    int m_omittedOutputs = 0;
};
