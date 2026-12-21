// Eclipse - validation of a bounded, ordinary RIFF PCM header without a media decoder.
#pragma once

#include <QByteArrayView>
#include <QtEndian>
#include <optional>

namespace plain_pcm_wave {

struct Format {
    int rate;
    int channels;
    quint32 sampleFrames;
};

inline std::optional<Format> header(QByteArrayView head, quint64 size)
{
    if (head.size() != 44 || head.first(4) != "RIFF" || head.sliced(8, 8) != "WAVEfmt " || head.sliced(36, 4) != "data")
        return std::nullopt;
    auto const u16 = [&](int at) { return qFromLittleEndian<quint16>(head.data() + at); };
    auto const u32 = [&](int at) { return qFromLittleEndian<quint32>(head.data() + at); };
    int const channels = u16(22);
    quint32 const rate = u32(24), pcm = u32(40);
    unsigned int const stride = unsigned(channels) * 2;
    if (quint64(u32(4)) + 8 != size || quint64(pcm) + 44 != size || u32(16) != 16 || u16(20) != 1 || u16(34) != 16
        || (channels != 1 && channels != 2) || rate < 8000 || rate > 192000 || u16(32) != stride
        || u32(28) != rate * stride || !pcm || pcm % stride)
        return std::nullopt;
    return Format{int(rate), channels, pcm / stride};
}

} // namespace plain_pcm_wave