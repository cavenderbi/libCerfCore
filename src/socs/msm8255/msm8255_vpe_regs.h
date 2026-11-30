#pragma once

#include <cstdint>

namespace cerfcore::msm8255_vpe {

inline constexpr uint32_t kVpeBase = 0xAD200000u;
inline constexpr uint32_t kVpeSize = 0x00100000u;
inline constexpr uint32_t kVicLine = 81u;

inline constexpr uint32_t kRegIntrEnable  = 0x20u;
inline constexpr uint32_t kRegIntrStatus  = 0x24u;
inline constexpr uint32_t kRegIntrClear   = 0x28u;
inline constexpr uint32_t kRegDl0Start    = 0x30u;
inline constexpr uint32_t kIntrDl0RoiDone = 1u << 0;
inline constexpr uint32_t kIntrClearMask  = 0x001FFFFFu;

inline constexpr uint32_t kRegSrcSize      = 0x10108u;
inline constexpr uint32_t kRegSrcp0        = 0x1010Cu;
inline constexpr uint32_t kRegSrcp1        = 0x10110u;
inline constexpr uint32_t kRegSrcYstride   = 0x1011Cu;
inline constexpr uint32_t kRegSrcFormat    = 0x10124u;
inline constexpr uint32_t kRegSrcUnpack    = 0x10128u;
inline constexpr uint32_t kRegOpMode       = 0x10138u;
inline constexpr uint32_t kRegPhaseXInit   = 0x1013Cu;
inline constexpr uint32_t kRegPhaseYInit   = 0x10140u;
inline constexpr uint32_t kRegPhaseXStep   = 0x10144u;
inline constexpr uint32_t kRegPhaseYStep   = 0x10148u;
inline constexpr uint32_t kRegBlendWord    = 0x1014Cu;
inline constexpr uint32_t kRegOutFormat    = 0x10150u;
inline constexpr uint32_t kRegOutPack      = 0x10154u;
inline constexpr uint32_t kRegOutSize      = 0x10164u;
inline constexpr uint32_t kRegOutp0        = 0x10168u;
inline constexpr uint32_t kRegOutp1        = 0x1016Cu;
inline constexpr uint32_t kRegOutYstride   = 0x10178u;
inline constexpr uint32_t kRegBgp0         = 0x101C0u;
inline constexpr uint32_t kRegBgYstride    = 0x101CCu;
inline constexpr uint32_t kRegBgFormat     = 0x101D4u;
inline constexpr uint32_t kRegBgUnpack     = 0x101D8u;
inline constexpr uint32_t kRegSrcXy        = 0x10200u;
inline constexpr uint32_t kRegBgXy         = 0x10204u;
inline constexpr uint32_t kRegSrcImageSize = 0x10208u;
inline constexpr uint32_t kRegBgImageSize  = 0x1020Cu;
inline constexpr uint32_t kRegScaleConfig  = 0x10230u;
inline constexpr uint32_t kRegUnnamed10250 = 0x10250u;

inline constexpr uint32_t kMainBase  = 0x10100u;
inline constexpr uint32_t kMainWords = (kRegUnnamed10250 - kMainBase) / 4u + 1u;

inline constexpr uint32_t kDeintBase  = 0x30000u;
inline constexpr uint32_t kDeintWords = 8u;

inline constexpr uint32_t kCoefBase  = 0x50400u;
inline constexpr uint32_t kCoefWords = 256u;
inline constexpr uint32_t kCoefMask  = 0x03FF03FFu;
inline constexpr uint32_t kTapBits   = 10u;

inline constexpr uint32_t kOpScaleX          = 1u << 0;
inline constexpr uint32_t kOpScaleY          = 1u << 1;
inline constexpr uint32_t kOpConvertYcbcr2Rgb = 1u << 2;
inline constexpr uint32_t kOpRotOn           = 1u << 8;
inline constexpr uint32_t kOpRot90           = 1u << 9;
inline constexpr uint32_t kOpFlipLr          = 1u << 10;
inline constexpr uint32_t kOpFlipUd          = 1u << 11;
inline constexpr uint32_t kOpBlendOn         = 1u << 12;
inline constexpr uint32_t kOpBlendSelectShift = 13u;
inline constexpr uint32_t kOpBlendReverse    = 1u << 15;
inline constexpr uint32_t kOpSrcChromaShift  = 18u;
inline constexpr uint32_t kOpSrcOffsite      = 1u << 20;
inline constexpr uint32_t kOpDstChromaShift  = 21u;
inline constexpr uint32_t kOpDstOffsite      = 1u << 23;
inline constexpr uint32_t kOpBlendCalphaTransp = 1u << 24;
inline constexpr uint32_t kOpBgChromaShift   = 25u;
inline constexpr uint32_t kOpBgOffsite       = 1u << 27;
inline constexpr uint32_t kOpDeintField      = 3u << 28;
inline constexpr uint32_t kOpDstYcbcr        = 1u << 30;

inline constexpr uint32_t kBlendSelectConstantAlpha = 2u;

inline constexpr uint32_t kScaleXMn       = 1u << 0;
inline constexpr uint32_t kScaleYMn       = 1u << 1;
inline constexpr uint32_t kScaleXSetShift = 2u;
inline constexpr uint32_t kScaleYSetShift = 4u;
inline constexpr uint32_t kScaleConfigModeled = 0x3Fu;

}
