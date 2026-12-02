#pragma once

#include "../atmel_maxtouch/maxtouch_layout.h"

#include <array>
#include <cstdint>

namespace cerfcore {

inline constexpr uint8_t kMxt224eFamilyId  = 0x81u;
inline constexpr uint8_t kMxt224eVariantId = 0x01u;
inline constexpr uint8_t kMxt224eVersion   = 0x10u;
inline constexpr uint8_t kMxt224eBuild     = 0xAAu;
inline constexpr uint8_t kMxt224eMatrixX   = 16u;
inline constexpr uint8_t kMxt224eMatrixY   = 14u;

inline constexpr uint16_t kMxt224eObjectCount = 18u;
inline constexpr uint16_t kMxt224eInfoBlockEnd =
    kMxtIdBytes + kMxt224eObjectCount * kMxtElementBytes + kMxtInfoCrcBytes;

inline constexpr uint16_t kMxt224eT37Start = kMxt224eInfoBlockEnd;
inline constexpr uint16_t kMxt224eT44Start = kMxt224eT37Start + 130u;
inline constexpr uint16_t kMxt224eT5Start  = kMxt224eT44Start + 1u;
inline constexpr uint16_t kMxt224eT6Start  = kMxt224eT5Start + 9u;
inline constexpr uint16_t kMxt224eT38Start = kMxt224eT6Start + 6u;
inline constexpr uint16_t kMxt224eT7Start  = kMxt224eT38Start + 8u;
inline constexpr uint16_t kMxt224eT8Start  = kMxt224eT7Start + 3u;
inline constexpr uint16_t kMxt224eT9Start  = kMxt224eT8Start + 10u;
inline constexpr uint16_t kMxt224eT15Start = kMxt224eT9Start + 35u;
inline constexpr uint16_t kMxt224eT18Start = kMxt224eT15Start + 11u;
inline constexpr uint16_t kMxt224eT19Start = kMxt224eT18Start + 2u;
inline constexpr uint16_t kMxt224eT23Start = kMxt224eT19Start + 16u;
inline constexpr uint16_t kMxt224eT25Start = kMxt224eT23Start + 15u;
inline constexpr uint16_t kMxt224eT40Start = kMxt224eT25Start + 14u;
inline constexpr uint16_t kMxt224eT42Start = kMxt224eT40Start + 5u;
inline constexpr uint16_t kMxt224eT46Start = kMxt224eT42Start + 8u;
inline constexpr uint16_t kMxt224eT47Start = kMxt224eT46Start + 9u;
inline constexpr uint16_t kMxt224eT48Start = kMxt224eT47Start + 10u;
inline constexpr uint16_t kMxt224eMapEnd   = kMxt224eT48Start + 54u;

inline constexpr uint16_t kMxt224eNvmBytes = kMxt224eMapEnd - kMxt224eT38Start;
inline constexpr uint16_t kMxt224eT46ModeOff = 1u;

inline constexpr std::array<MaxTouchObject, kMxt224eObjectCount> kMxt224eObjects = {{
    {kMxtT37, kMxt224eT37Start, 130u, 0u}, {kMxtT44, kMxt224eT44Start, 1u, 0u},
    {kMxtT5, kMxt224eT5Start, 9u, 0u},     {kMxtT6, kMxt224eT6Start, 6u, 1u},
    {kMxtT38, kMxt224eT38Start, 8u, 0u},   {kMxtT7, kMxt224eT7Start, 3u, 0u},
    {kMxtT8, kMxt224eT8Start, 10u, 0u},    {kMxtT9, kMxt224eT9Start, 35u, kMxtT9Touches},
    {kMxtT15, kMxt224eT15Start, 11u, 1u},  {kMxtT18, kMxt224eT18Start, 2u, 0u},
    {kMxtT19, kMxt224eT19Start, 16u, 1u},  {kMxtT23, kMxt224eT23Start, 15u, 1u},
    {kMxtT25, kMxt224eT25Start, 14u, 1u},  {kMxtT40, kMxt224eT40Start, 5u, 0u},
    {kMxtT42, kMxt224eT42Start, 8u, 1u},   {kMxtT46, kMxt224eT46Start, 9u, 1u},
    {kMxtT47, kMxt224eT47Start, 10u, 0u},  {kMxtT48, kMxt224eT48Start, 54u, 1u},
}};

inline constexpr std::array<MaxTouchFreeRunCurve, 4> kMxt224eFreeRun = {{
    {16u, {532.3, 287.2, 234.2, 197.3, 170.2, 150.2, 134.2, 121.3, 110.2, 101.3, 94.2}},
    {18u, {484.3, 273.3, 224.3, 190.2, 165.3, 146.2, 130.2, 118.2, 108.3, 99.2, 92.3}},
    {20u, {443.2, 259.2, 215.2, 183.2, 160.3, 142.2, 127.2, 116.3, 106.2, 98.2, 90.2}},
    {22u, {409.3, 247.2, 206.2, 177.3, 155.2, 138.2, 124.3, 113.3, 104.3, 96.3, 89.3}},
}};

static_assert(MxtLayoutConsistent(kMxt224eObjects));
static_assert(MxtMapEnd(kMxt224eObjects) == kMxt224eMapEnd);
static_assert(MxtReportIdCount(kMxt224eObjects) == 18u);
static_assert(MxtFreeRunOrdered(kMxt224eFreeRun));

}
