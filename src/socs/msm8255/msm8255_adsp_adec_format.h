#pragma once

#include "../../host/host_audio_decoder.h"
#include "msm8255_adsp_streams.h"

#include <optional>

namespace cerfcore {

std::optional<HostAudioFormat> Msm8255AdecFormat(const Msm8255AdspStream& stream);
std::optional<uint32_t>        Msm8255WmaProDecodeFlags(const Msm8255AdspStream& stream);
std::optional<uint32_t>        Msm8255WmaOffsetFieldBits(const Msm8255AdspStream& stream);

}
