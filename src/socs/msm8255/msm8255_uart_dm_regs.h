#pragma once

#include <cstdint>

namespace cerfcore::msm8255_uart_dm {

inline constexpr uint32_t kRegMr1      = 0x00u;
inline constexpr uint32_t kRegMr2      = 0x04u;
inline constexpr uint32_t kRegCsrSr    = 0x08u;
inline constexpr uint32_t kRegCrMisr   = 0x10u;
inline constexpr uint32_t kRegImrIsr   = 0x14u;
inline constexpr uint32_t kRegIpr      = 0x18u;
inline constexpr uint32_t kRegTfwr     = 0x1Cu;
inline constexpr uint32_t kRegRfwr     = 0x20u;
inline constexpr uint32_t kRegDmrx     = 0x34u;
inline constexpr uint32_t kRegIrdaSnap = 0x38u;
inline constexpr uint32_t kRegDmen     = 0x3Cu;
inline constexpr uint32_t kRegNcfTx    = 0x40u;
inline constexpr uint32_t kRegBadr     = 0x44u;
inline constexpr uint32_t kRegFifo     = 0x70u;
inline constexpr uint32_t kFifoWindowBytes = 0x10u;

inline constexpr uint32_t kFifoRamWords   = 128u;
inline constexpr uint32_t kRamAddressMask = 0x7Fu;
inline constexpr uint32_t kBadrReset      = 0x40u;
inline constexpr uint32_t kBurstBytes     = 16u;

inline constexpr uint32_t kCsrMask    = 0xFFu;
inline constexpr uint32_t kMr2Mask    = 0x3FFu;
inline constexpr uint32_t kMr2Modeled = 0x3Fu;
inline constexpr uint32_t kImrMask    = 0xFFu;
inline constexpr uint32_t kCrMask     = 0xFFFu;

inline constexpr uint32_t kMr1RfrLevel0Mask = 0x3Fu;
inline constexpr uint32_t kMr1CtsCtl        = 1u << 6;
inline constexpr uint32_t kMr1RxRdyCtl      = 1u << 7;
inline constexpr uint32_t kMr1RfrLevel1Mask = 0xFFFFFF00u;
inline constexpr uint32_t kMr1RfrLevel1Shift = 2u;

inline constexpr uint32_t kMr2BitsShift  = 4u;
inline constexpr uint32_t kMr2StopShift  = 2u;
inline constexpr uint32_t kMr2StopOne    = 1u;
inline constexpr uint32_t kMr2StopTwo    = 3u;
inline constexpr uint32_t kMr2ParityNone = 0u;
inline constexpr uint32_t kMr2ParityEven = 1u;
inline constexpr uint32_t kMr2ParityOdd  = 2u;

inline constexpr uint32_t kIprStaleLsbMask = 0x1Fu;
inline constexpr uint32_t kIprStaleMsbMask = 0xFFFFFF80u;
inline constexpr uint32_t kIprStaleMsbShift = 2u;

inline constexpr uint32_t kSrRxReady = 1u << 0;
inline constexpr uint32_t kSrRxFull  = 1u << 1;
inline constexpr uint32_t kSrTxReady = 1u << 2;
inline constexpr uint32_t kSrTxEmpty = 1u << 3;

inline constexpr uint32_t kIsrTxLev      = 1u << 0;
inline constexpr uint32_t kIsrRxStale    = 1u << 3;
inline constexpr uint32_t kIsrRxLev      = 1u << 4;
inline constexpr uint32_t kIsrDeltaCts   = 1u << 5;
inline constexpr uint32_t kIsrCurrentCts = 1u << 6;
inline constexpr uint32_t kIsrTxReady    = 1u << 7;

inline constexpr uint32_t kDmenTx = 1u << 0;
inline constexpr uint32_t kDmenRx = 1u << 1;

inline constexpr uint32_t kCrRxEnable  = 1u << 0;
inline constexpr uint32_t kCrRxDisable = 1u << 1;
inline constexpr uint32_t kCrTxEnable  = 1u << 2;
inline constexpr uint32_t kCrTxDisable = 1u << 3;

inline constexpr uint32_t kChanNone       = 0x0u;
inline constexpr uint32_t kChanResetRx    = 0x1u;
inline constexpr uint32_t kChanResetTx    = 0x2u;
inline constexpr uint32_t kChanResetError = 0x3u;
inline constexpr uint32_t kChanStartBreak = 0x5u;
inline constexpr uint32_t kChanStopBreak  = 0x6u;
inline constexpr uint32_t kChanResetCts   = 0x7u;
inline constexpr uint32_t kChanResetStale = 0x8u;
inline constexpr uint32_t kChanRfrLow     = 0xDu;
inline constexpr uint32_t kChanRfrHigh    = 0xEu;

inline constexpr uint32_t kGenNone              = 0x0u;
inline constexpr uint32_t kGenProtectionEnable  = 0x1u;
inline constexpr uint32_t kGenProtectionDisable = 0x2u;
inline constexpr uint32_t kGenClearTxReady      = 0x3u;
inline constexpr uint32_t kGenStaleEnable       = 0x5u;
inline constexpr uint32_t kGenStaleDisable      = 0x6u;

inline constexpr uint32_t kCsrDivisors[16] = {1536u, 768u, 384u, 192u, 96u, 48u, 32u, 24u,
                                              16u,   12u,  8u,   6u,   4u,  3u,  2u,  1u};

inline constexpr uint32_t kSamplesPerBit = 16u;

}
