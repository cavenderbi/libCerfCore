#pragma once

#include <cstdint>

namespace cerfcore::msm8255_qup {

inline constexpr uint32_t kGsbiBase   = 0xA8300000u;
inline constexpr uint32_t kWindowSize = 0x1800u;
inline constexpr uint32_t kQupOffset  = 0x1000u;

inline constexpr uint32_t kRegGsbiCtrl     = 0x000u;
inline constexpr uint32_t kRegConfig       = kQupOffset + 0x000u;
inline constexpr uint32_t kRegState        = kQupOffset + 0x004u;
inline constexpr uint32_t kRegIoMode       = kQupOffset + 0x008u;
inline constexpr uint32_t kRegSwReset      = kQupOffset + 0x00Cu;
inline constexpr uint32_t kRegOperational  = kQupOffset + 0x018u;
inline constexpr uint32_t kRegErrorFlags   = kQupOffset + 0x01Cu;
inline constexpr uint32_t kRegErrorFlagsEn = kQupOffset + 0x020u;
inline constexpr uint32_t kRegMxOutputCnt  = kQupOffset + 0x100u;
inline constexpr uint32_t kRegOutFifoCnt   = kQupOffset + 0x10Cu;
inline constexpr uint32_t kRegOutFifo      = kQupOffset + 0x110u;
inline constexpr uint32_t kRegMxWriteCnt   = kQupOffset + 0x150u;
inline constexpr uint32_t kRegMxInputCnt   = kQupOffset + 0x200u;
inline constexpr uint32_t kRegMxReadCnt    = kQupOffset + 0x208u;
inline constexpr uint32_t kRegInFifoCnt    = kQupOffset + 0x214u;
inline constexpr uint32_t kRegInFifo       = kQupOffset + 0x218u;
inline constexpr uint32_t kRegI2cClkCtl    = kQupOffset + 0x400u;
inline constexpr uint32_t kRegI2cStatus    = kQupOffset + 0x404u;

inline constexpr uint32_t kGsbiProtocolShift = 4u;
inline constexpr uint32_t kGsbiProtocolField = 7u << kGsbiProtocolShift;
inline constexpr uint32_t kGsbiProtocolNone  = 0u;
inline constexpr uint32_t kGsbiProtocolI2c   = 2u;

inline constexpr uint32_t kConfigN             = 0x1Fu;
inline constexpr uint32_t kConfigN16BitItems   = 15u;
inline constexpr uint32_t kConfigNoOutput      = 1u << 6;
inline constexpr uint32_t kConfigNoInput       = 1u << 7;
inline constexpr uint32_t kConfigMiniCoreShift = 8u;
inline constexpr uint32_t kConfigMiniCoreField = 0xFu << kConfigMiniCoreShift;
inline constexpr uint32_t kMiniCoreI2cMaster   = 2u;
inline constexpr uint32_t kConfigClockAutoGate = 1u << 13;
inline constexpr uint32_t kConfigWritable      = kConfigN | kConfigNoOutput | kConfigNoInput |
                                                 kConfigMiniCoreField | kConfigClockAutoGate;

inline constexpr uint32_t kStateField    = 3u;
inline constexpr uint32_t kStateReset    = 0u;
inline constexpr uint32_t kStateRun      = 1u;
inline constexpr uint32_t kStatePause    = 3u;
inline constexpr uint32_t kStateValid    = 1u << 2;
inline constexpr uint32_t kStateMastGen  = 1u << 4;
inline constexpr uint32_t kStateWritable = kStateField | kStateValid | kStateMastGen;

inline constexpr uint32_t kBlockSizeField      = 2u;
inline constexpr uint32_t kFifoSizeField       = 3u;
inline constexpr uint32_t kIoModeGeometry      = kBlockSizeField | (kFifoSizeField << 2) |
                                                 (kBlockSizeField << 5) | (kFifoSizeField << 7);
inline constexpr uint32_t kIoModeGeometryField = 0x3FFu;
inline constexpr uint32_t kOutputModeShift     = 10u;
inline constexpr uint32_t kInputModeShift      = 12u;
inline constexpr uint32_t kModeField           = 3u;
inline constexpr uint32_t kModeFifo            = 0u;
inline constexpr uint32_t kModeBlock           = 1u;
inline constexpr uint32_t kUnpackEn            = 1u << 14;
inline constexpr uint32_t kPackEn              = 1u << 15;
inline constexpr uint32_t kOutputBitShiftEn    = 1u << 16;
inline constexpr uint32_t kIoModeWritable      = 0x1FC00u;

inline constexpr uint32_t kBlockBytes = kBlockSizeField * 16u;
inline constexpr uint32_t kFifoBytes  = kBlockBytes * (2u << kFifoSizeField);
inline constexpr uint32_t kItemBytes  = 2u;
inline constexpr uint32_t kFifoItems  = kFifoBytes / kItemBytes;
inline constexpr uint32_t kBlockItems = kBlockBytes / kItemBytes;

inline constexpr uint32_t kOutNotEmpty      = 1u << 4;
inline constexpr uint32_t kInNotEmpty       = 1u << 5;
inline constexpr uint32_t kOutFull          = 1u << 6;
inline constexpr uint32_t kInFull           = 1u << 7;
inline constexpr uint32_t kOutSvc           = 1u << 8;
inline constexpr uint32_t kInSvc            = 1u << 9;
inline constexpr uint32_t kMxOutputDone     = 1u << 10;
inline constexpr uint32_t kMxInputDone      = 1u << 11;
inline constexpr uint32_t kOutBlockWriteReq = 1u << 12;
inline constexpr uint32_t kInBlockReadReq   = 1u << 13;
inline constexpr uint32_t kOperationalLevel = kOutNotEmpty | kInNotEmpty | kOutFull | kInFull;
inline constexpr uint32_t kOperationalLatch = 0x3F00u;
inline constexpr uint32_t kOutputEvents     = kOutSvc | kMxOutputDone | kOutBlockWriteReq;
inline constexpr uint32_t kInputEvents      = kInSvc | kMxInputDone | kInBlockReadReq;

inline constexpr uint32_t kErrorFlagsField = 0x7Cu;

inline constexpr uint32_t kItemBits    = 16u;
inline constexpr uint32_t kItemMask    = 0xFFFFu;
inline constexpr uint16_t kInDataTag   = 5u << 8;
inline constexpr uint32_t kClkCtlWritable  = 0x7FFu;
inline constexpr uint32_t kSwResetCommand  = 1u;
inline constexpr uint32_t kStatusNack      = 1u << 3;
inline constexpr uint32_t kStatusBusActive = 1u << 8;
inline constexpr uint32_t kStatusBusMaster = 1u << 9;
inline constexpr uint32_t kStatusWritable  = 0xFFFFFCu;

inline constexpr uint32_t kQupCoreClock = 80u;

}
