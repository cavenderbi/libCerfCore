#pragma once

#include <cstdint>

namespace cerfcore {

inline constexpr uint32_t kMsm8255VidcChannels = 4u;

}

namespace cerfcore::msm8255_vidc {

inline constexpr uint32_t kIntrFwDone    = 0x020u;
inline constexpr uint32_t kIntrFrameDone = 0x100u;

inline constexpr uint32_t kStdSelEncoderOn = 0x10u;

inline constexpr uint32_t kMemStructLinear    = 0u;
inline constexpr uint32_t kMemStructTile16x16 = 2u;
inline constexpr uint32_t kMemStructTile64x32 = 3u;

inline constexpr uint32_t kProfileH264Baseline            = 0u;
inline constexpr uint32_t kProfileH264Main                = 1u;
inline constexpr uint32_t kProfileH264High                = 2u;
inline constexpr uint32_t kProfileH264ConstrainedBaseline = 3u;
inline constexpr uint32_t kProfileMpeg4Simple             = 0u;
inline constexpr uint32_t kProfileMpeg4AdvancedSimple     = 1u;
inline constexpr uint32_t kProfileVc1Advanced             = 2u;
inline constexpr uint32_t kLevelShift                     = 8u;
inline constexpr uint32_t kLevelMpeg4Level3b              = 7u;

inline constexpr uint32_t kErrUnsupportedFeatureInProfile = 27u;
inline constexpr uint32_t kErrResolutionNotSupported      = 28u;
inline constexpr uint32_t kErrHeaderNotFound              = 52u;

inline constexpr uint32_t kOperationFailedShift = 1u;
inline constexpr uint32_t kOutputOrderDecode    = 1u;
inline constexpr uint32_t kErrorControlOn       = 0u;
inline constexpr uint32_t kPostFilterOn         = 1u;

inline constexpr uint32_t kMaxFrameDimension = 1280u;
inline constexpr uint32_t kMaxMacroblocks    = 3600u;

inline constexpr uint32_t kRegDecEos              = 0x028u;
inline constexpr uint32_t kRegDecUnitSize         = 0x054u;
inline constexpr uint32_t kRegDecPostFilter       = 0x124u;
inline constexpr uint32_t kRegDecErrorControl     = 0x13Cu;
inline constexpr uint32_t kRegDecYAddress         = 0x400u;
inline constexpr uint32_t kRegDecCAddress         = 0x404u;
inline constexpr uint32_t kRegDecDisplayStatus    = 0x408u;
inline constexpr uint32_t kRegDecInputFrameNum    = 0x410u;
inline constexpr uint32_t kRegDecRefBuffer        = 0x900u;
inline constexpr uint32_t kRegDecComvBuffer       = 0x904u;
inline constexpr uint32_t kRegDecRefBufferZero    = 0x908u;
inline constexpr uint32_t kRegDecCropHorizontal   = 0xC00u;
inline constexpr uint32_t kRegDecCropVertical     = 0xC04u;
inline constexpr uint32_t kRegDecConsumed         = 0xC08u;
inline constexpr uint32_t kRegDecProfile          = 0xC0Cu;
inline constexpr uint32_t kRegDecDpbBytes         = 0xC10u;
inline constexpr uint32_t kRegDecComvBytes        = 0xD08u;
inline constexpr uint32_t kRegDecodeOrder         = 0xE04u;
inline constexpr uint32_t kRegDecMinDpb           = 0xE10u;
inline constexpr uint32_t kRegDecDpbCount         = 0xE14u;
inline constexpr uint32_t kRegDecDpbBuffer0       = 0xE18u;
inline constexpr uint32_t kRegDecReleaseMask      = 0xE98u;
inline constexpr uint32_t kRegDecTagTop           = 0xEA8u;
inline constexpr uint32_t kRegDecExtradataRequest = 0xEACu;
inline constexpr uint32_t kRegDecDisplayFrameType = 0xEB4u;
inline constexpr uint32_t kRegDecInputTag         = 0xEE0u;
inline constexpr uint32_t kRegDecTagBottom        = 0xEE4u;
inline constexpr uint32_t kRegDecFlushRequest     = 0xEE8u;

inline constexpr uint32_t kFrameNotCoded = 0u;
inline constexpr uint32_t kFrameI        = 1u;
inline constexpr uint32_t kFrameP        = 2u;
inline constexpr uint32_t kFrameB        = 3u;
inline constexpr uint32_t kFrameIdrBit   = 0x10u;
inline constexpr uint32_t kFrameFieldInputBit = 0x4u;
inline constexpr uint32_t kFrameTypeMask      = 0x3u;

}
