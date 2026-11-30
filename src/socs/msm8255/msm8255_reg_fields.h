#pragma once

#include <cstdint>

namespace cerfcore::msm8255_reg_fields {

inline constexpr uint32_t kHalfMask = 0xFFFFu;

inline constexpr uint32_t Low(uint32_t word, uint32_t mask = kHalfMask) { return word & mask; }
inline constexpr uint32_t High(uint32_t word, uint32_t mask = kHalfMask) { return (word >> 16) & mask; }

}
