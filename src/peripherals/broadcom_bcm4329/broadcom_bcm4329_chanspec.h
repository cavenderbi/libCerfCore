#pragma once

#include <cstdint>

namespace cerfcore {

constexpr uint16_t kBcm4329ChanspecBand2G  = 0x2000u;
constexpr uint16_t kBcm4329ChanspecBw20    = 0x0800u;
constexpr uint16_t kBcm4329ChanspecCtlNone = 0x0300u;
constexpr uint16_t kBcm4329Chanspec2G20Mhz =
    kBcm4329ChanspecBand2G | kBcm4329ChanspecBw20 | kBcm4329ChanspecCtlNone;

}
