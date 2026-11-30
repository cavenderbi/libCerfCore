#pragma once

#include <cstdint>

namespace cerfcore::msm8255_vfe {

inline constexpr uint32_t kVfeBase = 0xA6000000u;
inline constexpr uint32_t kVfeSize = 0x00100000u;
inline constexpr int      kVicLine = 64 + 23;

inline constexpr uint32_t kRegHwVersion   = 0x000u;
inline constexpr uint32_t kRegGlobalReset = 0x004u;
inline constexpr uint32_t kRegModuleCfg   = 0x010u;
inline constexpr uint32_t kRegIrqCompMask = 0x034u;
inline constexpr uint32_t kRegBusXbarCfg0 = 0x040u;
inline constexpr uint32_t kRegBusXbarCfg1 = 0x044u;
inline constexpr uint32_t kRegBusPingPongStatus = 0x180u;
inline constexpr uint32_t kRegCamifCommand = 0x1E0u;
inline constexpr uint32_t kRegBpcFrameInfo = 0x358u;
inline constexpr uint32_t kRegAsfFrameInfo = 0x4C4u;
inline constexpr uint32_t kUniformFrameInfo = 0u;
inline constexpr uint32_t kRegRegUpdateCmd = 0x260u;
inline constexpr uint32_t kRegFramedropEncYCfg         = 0x504u;
inline constexpr uint32_t kRegFramedropEncCbcrCfg      = 0x508u;
inline constexpr uint32_t kRegFramedropEncYPattern     = 0x50Cu;
inline constexpr uint32_t kRegFramedropEncCbcrPattern  = 0x510u;
inline constexpr uint32_t kRegFramedropViewYCfg        = 0x514u;
inline constexpr uint32_t kRegFramedropViewCbcrCfg     = 0x518u;
inline constexpr uint32_t kRegFramedropViewYPattern    = 0x51Cu;
inline constexpr uint32_t kRegFramedropViewCbcrPattern = 0x520u;

inline constexpr uint32_t kImageMasters       = 7u;
inline constexpr uint32_t kRegImageMaster0    = 0x04Cu;
inline constexpr uint32_t kImageMasterStride  = 0x18u;
inline constexpr uint32_t kMasterCfg          = 0x00u;
inline constexpr uint32_t kMasterPing         = 0x04u;
inline constexpr uint32_t kMasterPong         = 0x08u;
inline constexpr uint32_t kMasterImageSize    = 0x10u;
inline constexpr uint32_t kMasterBufferCfg    = 0x14u;
inline constexpr uint32_t kMasterCfgEnable    = 1u << 0;

inline constexpr uint32_t kStatsMasters       = 7u;
inline constexpr uint32_t kRegStatsMaster0    = 0x0F4u;
inline constexpr uint32_t kStatsMasterStride  = 0x0Cu;
inline constexpr uint32_t kStatsPing          = 0x00u;
inline constexpr uint32_t kStatsPong          = 0x04u;
inline constexpr uint32_t kStatsEnableBits[kStatsMasters] = {5u, 6u, 7u, 8u, 9u, 15u, 18u};
inline constexpr uint32_t kStatsPingPongFirstBit = kImageMasters;
inline constexpr uint32_t kStatsOutputBytes[] = {512u, 648u, 2112u, 2048u, 2048u, 512u};
inline constexpr uint32_t kStatsWithOutput = sizeof(kStatsOutputBytes) / sizeof(kStatsOutputBytes[0]);

inline constexpr uint32_t kIrq0CamifSof          = 1u << 0;
inline constexpr uint32_t kIrq0CamifEof          = 1u << 2;
inline constexpr uint32_t kIrq0RegUpdate         = 1u << 5;
inline constexpr uint32_t kIrq0StatsFirstBit     = 13u;
inline constexpr uint32_t kIrq0CompositeFirstBit = 21u;
inline constexpr uint32_t kIrq0StatsComposite    = 1u << 24;
inline constexpr uint32_t kImageComposites       = 3u;
inline constexpr uint32_t kCompositeMasterMask   = 0x7Fu;
inline constexpr uint32_t kBufferAddressMask     = 0xFFFFFFF8u;

inline constexpr uint32_t kRegCamifEpochLines = 0x200u;
inline constexpr uint32_t kEpochCount         = 2u;
inline constexpr uint32_t kEpochLineMask      = 0x3FFFu;
inline constexpr uint32_t kEpochLineStride    = 16u;
inline constexpr uint32_t kIrq0EpochFirstBit  = 3u;

inline constexpr uint32_t kRegAxiCmd            = 0x1D8u;
inline constexpr uint32_t kAxiHaltClear         = 0u;
inline constexpr uint32_t kAxiHalt              = 1u;
inline constexpr uint32_t kIrqStatus1AxiHaltAck = 0x00800000u;

inline constexpr uint32_t kRegTestGenCmd = 0x5C4u;
inline constexpr uint32_t kTestGenGo     = 1u;
inline constexpr uint32_t kTestGenStop   = 2u;

inline constexpr uint32_t kRegDmiCfg  = 0x598u;
inline constexpr uint32_t kRegDmiAddr = 0x59Cu;

inline constexpr uint32_t kCamifCommandModeMask  = 3u;
inline constexpr uint32_t kCamifStopAtBoundary   = 0u;
inline constexpr uint32_t kCamifStart            = 1u;
inline constexpr uint32_t kCamifStopImmediately  = 2u;
inline constexpr uint32_t kCamifClearStatus      = 1u << 2;
inline constexpr uint32_t kRegUpdateTrigger      = 1u;
inline constexpr uint32_t kRegIrqCmd      = 0x018u;
inline constexpr uint32_t kRegIrqMask0    = 0x01Cu;
inline constexpr uint32_t kRegIrqMask1    = 0x020u;
inline constexpr uint32_t kRegIrqClear0   = 0x024u;
inline constexpr uint32_t kRegIrqClear1   = 0x028u;
inline constexpr uint32_t kRegIrqStatus0  = 0x02Cu;
inline constexpr uint32_t kRegIrqStatus1  = 0x030u;
inline constexpr uint32_t kRegBusCmd      = 0x038u;
inline constexpr uint32_t kRegBusPmCmd    = 0x188u;
inline constexpr uint32_t kRegBusPmStatsFirst = 0x190u;
inline constexpr uint32_t kRegBusPmStatsLast  = 0x1C4u;
inline constexpr uint32_t kRegDmiDataLo   = 0x5A4u;
inline constexpr uint32_t kRegAxiCfg      = 0x600u;

inline constexpr uint32_t kHwVersion           = 0x00030212u;
inline constexpr uint32_t kResetUponResetCmd   = 0x000003FFu;
inline constexpr uint32_t kResetUponStopCmd    = 0x000003EFu;
inline constexpr uint32_t kIrqCmdGlobalClear   = 0x00000001u;
inline constexpr uint32_t kIrqStatus1ResetAck  = 0x00400000u;
inline constexpr uint32_t kBusCmdReloadMasters = 0x00007FFFu;
inline constexpr uint32_t kBusPmStatsStub      = 0u;

inline constexpr uint32_t kConfigWordCount = kRegAxiCfg / 4u + 1u;

struct ConfigRun {
    uint32_t first;
    uint32_t last;
};

inline constexpr ConfigRun kGuestConfigRuns[] = {
    {0x00Cu, 0x014u}, {0x034u, 0x034u}, {0x03Cu, 0x144u}, {0x158u, 0x17Cu}, {0x18Cu, 0x18Cu},
    {0x1E4u, 0x200u}, {0x264u, 0x354u}, {0x35Cu, 0x4C0u}, {0x4C8u, 0x590u}, {0x5C8u, 0x5E4u},
    {0x5F0u, 0x5F4u},
};

}
