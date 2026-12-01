#pragma once

#include <cstdint>

namespace cerfcore {

constexpr uint32_t kAacSamplingIndexes = 13u;

struct AacBandLayout {
    const uint16_t* offsets = nullptr;
    uint32_t        bands   = 0;
};

AacBandLayout AacLongWindowBands(uint32_t sampling_index);
AacBandLayout AacShortWindowBands(uint32_t sampling_index);

}
