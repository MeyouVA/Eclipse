// Eclipse - bounded project-local PCM inspection for a fixed-duration Storyboard slip.
#pragma once

#include "EclipseExport.h"

#include <QByteArray>
#include <QString>
#include <QVector>

struct BoardProject;

class ECLIPSE_BOARD_MODEL_API BoardSoundSlipSource {
public:
    static BoardSoundSlipSource read(BoardProject const& project, QString const& projectFile, bool waveform);

    QString const& issue() const { return m_issue; }
    QByteArray const& signature() const { return m_signature; }
    // -1 means not even a beginning-of-file placement has a complete source window.
    int maximumOffset(int length, double fps) const;
    QVector<quint16> peaks(int first, int frames, double fps) const;

private:
    static constexpr int peakBlock = 256;
    quint16 peakAt(qint64 frame) const;

    QString m_issue;
    QByteArray m_signature;
    QByteArray m_pcm;
    QVector<quint16> m_peaks;
    qint64 m_pcmFrames = 0;
    int m_rate = 0;
    int m_channels = 0;
};
