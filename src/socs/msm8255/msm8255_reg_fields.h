#pragma once

#include <cstdint>

namespace cerfcore::msm8255_reg_fields {

inline constexpr uint32_t kHalfBits = 16u;
inline constexpr uint32_t kHalfMask = 0xFFFFu;

inline constexpr uint32_t Low(uint32_t word, uint32_t mask = kHalfMask) { return word & mask; }
inline constexpr uint32_t High(uint32_t word, uint32_t mask = kHalfMask) { return (word >> kHalfBits) & mask; }
inline constexpr uint64_t AppendHalf(uint64_t value, uint32_t half) { return (value << kHalfBits) | Low(half); }
inline constexpr uint32_t Join(uint32_t low, uint32_t high) { return static_cast<uint32_t>(AppendHalf(Low(high), low)); }

}
