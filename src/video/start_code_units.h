#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cerfcore {

struct StartCodeUnit {
    size_t offset = 0;
    size_t bytes  = 0;
};

inline constexpr uint8_t kAnnexBStartCode[] = {0u, 0u, 0u, 1u};

std::vector<StartCodeUnit> SplitStartCodeUnits(const uint8_t* data, size_t bytes);

}
