#pragma once

#include <cstdint>

namespace cerfcore::msm8255_rotator {

inline constexpr uint32_t kRotatorBase = 0xA3E00000u;
inline constexpr uint32_t kRotatorSize = 0x00100000u;
inline constexpr uint32_t kVicLine     = 84u;

inline constexpr uint32_t kRegIntrEnable  = 0x20u;
inline constexpr uint32_t kRegIntrStatus  = 0x24u;
inline constexpr uint32_t kRegIntrClear   = 0x28u;
inline constexpr uint32_t kRegStart       = 0x30u;
inline constexpr uint32_t kRegActive      = 0x38u;
inline constexpr uint32_t kRegMaxBurst    = 0x50u;
inline constexpr uint32_t kRegSwReset     = 0x74u;
inline constexpr uint32_t kIntrDone       = 1u << 0;
inline constexpr uint32_t kIntrAxiError   = 1u << 1;
inline constexpr uint32_t kIntrMask       = kIntrDone | kIntrAxiError;

inline constexpr uint32_t kRegSrcSize      = 0x1108u;
inline constexpr uint32_t kRegSrcp0        = 0x110Cu;
inline constexpr uint32_t kRegSrcp1        = 0x1110u;
inline constexpr uint32_t kRegSrcp2        = 0x1114u;
inline constexpr uint32_t kRegUnnamed1118  = 0x1118u;
inline constexpr uint32_t kRegSrcYstride1  = 0x111Cu;
inline constexpr uint32_t kRegSrcYstride2  = 0x1120u;
inline constexpr uint32_t kRegSrcFormat    = 0x1124u;
inline constexpr uint32_t kRegSrcUnpack    = 0x1128u;
inline constexpr uint32_t kRegSubBlockCfg  = 0x1138u;
inline constexpr uint32_t kRegOutPack      = 0x1154u;
inline constexpr uint32_t kRegOutp0        = 0x1168u;
inline constexpr uint32_t kRegOutp1        = 0x116Cu;
inline constexpr uint32_t kRegUnnamed1174  = 0x1174u;
inline constexpr uint32_t kRegOutYstride1  = 0x1178u;
inline constexpr uint32_t kRegOutYstride2  = 0x117Cu;
inline constexpr uint32_t kRegSrcXy        = 0x1200u;
inline constexpr uint32_t kRegSrcImageSize = 0x1208u;

inline constexpr uint32_t kJobBase  = 0x1100u;
inline constexpr uint32_t kJobWords = (kRegSrcImageSize - kJobBase) / 4u + 1u;

inline constexpr uint32_t kSubRotOn         = 1u << 8;
inline constexpr uint32_t kSubRot90         = 1u << 9;
inline constexpr uint32_t kSubFlipLr        = 1u << 10;
inline constexpr uint32_t kSubFlipUd        = 1u << 11;
inline constexpr uint32_t kSubChromaShift   = 18u;
inline constexpr uint32_t kSubModeled       = kSubRotOn | kSubRot90 | kSubFlipLr | kSubFlipUd | (3u << kSubChromaShift);

inline constexpr uint32_t kSrcFetchTileSize = 1u << 22;
inline constexpr uint32_t kSizeMask         = 0x1FFFu;

}
