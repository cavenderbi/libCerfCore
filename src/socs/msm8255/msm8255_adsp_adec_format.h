#pragma once

#include "../../host/host_audio_decoder.h"
#include "msm8255_adsp_streams.h"

#include <optional>

namespace cerfcore {

struct Msm8255AacRawStream {
    std::optional<uint32_t> sampling_index;
    uint32_t                channels       = 0;
    bool                    low_complexity = false;
};

struct Msm8255AdecStreamInfo {
    uint32_t channels       = 0;
    uint32_t sample_rate    = 0;
    uint32_t bitstream_info = 0;
};

std::optional<HostAudioFormat> Msm8255AdecFormat(const Msm8255AdspStream& stream);
Msm8255AdecStreamInfo          Msm8255AdecDecodedInfo(const Msm8255AdspStream& stream, uint32_t out_rate,
                                                      uint32_t out_channels, HostAacExtension extension);
std::optional<uint32_t>        Msm8255WmaProDecodeFlags(const Msm8255AdspStream& stream);
std::optional<uint32_t>        Msm8255WmaOffsetFieldBits(const Msm8255AdspStream& stream);
bool                           Msm8255AacPseudoRawFraming(const Msm8255AdspStream& stream);
std::optional<Msm8255AacRawStream> Msm8255AacRawFraming(const Msm8255AdspStream& stream);

}
