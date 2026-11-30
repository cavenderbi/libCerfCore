#pragma once

#include "../atmel_maxtouch/maxtouch_layout.h"

#include <array>
#include <cstdint>

namespace cerfcore {

inline constexpr std::array<MaxTouchObject, 17> kMxt224Objects = {{
    {kMxtT5, 242u, 9u, 0u},    {kMxtT6, 251u, 6u, 1u},    {kMxtT38, 257u, 8u, 0u},
    {kMxtT7, 265u, 3u, 0u},    {kMxtT8, 268u, 8u, 0u},    {kMxtT9, 276u, 31u, kMxtT9Touches},
    {kMxtT15, 307u, 11u, 1u},  {kMxtT18, 318u, 2u, 0u},   {kMxtT19, 320u, 16u, 1u},
    {kMxtT20, 336u, 12u, 1u},  {kMxtT22, 348u, 17u, 1u},  {kMxtT23, 365u, 15u, 1u},
    {kMxtT24, 380u, 19u, 4u},  {kMxtT25, 399u, 14u, 1u},  {kMxtT27, 413u, 7u, 1u},
    {kMxtT28, 420u, 6u, 1u},   {kMxtT37, 112u, 130u, 0u},
}};

inline constexpr uint16_t kMxt224NvmBytes =
    static_cast<uint16_t>(MxtMapEnd(kMxt224Objects) - MxtFind(kMxt224Objects, kMxtT38)->start);

static_assert(MxtLayoutConsistent(kMxt224Objects));
static_assert(MxtReportIdCount(kMxt224Objects) == 23u);

}
