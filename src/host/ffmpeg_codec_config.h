#pragma once

#include <cstdint>
#include <vector>

struct AVCodecContext;

namespace cerfcore {

bool SetFfmpegCodecConfig(AVCodecContext* ctx, const std::vector<uint8_t>& bytes);

}
