#pragma once

#include "../../lcd/plane_sample.h"

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>

namespace cerfcore {

namespace msm8255_pixel_format {

inline constexpr uint32_t kFormatAlphaEnable = 1u << 8;
inline constexpr uint32_t kFormatCppShift    = 9u;
inline constexpr uint32_t kFormatUnpackShift = 13u;
inline constexpr uint32_t kFormatTight       = 1u << 17;
inline constexpr uint32_t kFormatAlignMsb    = 1u << 18;
inline constexpr uint32_t kFormatPlanesShift = 19u;
inline constexpr uint32_t kFormatSolidFill   = 1u << 22;
inline constexpr uint32_t kFormatChromaShift = 26u;
inline constexpr uint32_t kFormatFrameShift  = 29u;

inline constexpr std::array<uint32_t, 4> kBpcBits      = {4u, 5u, 6u, 8u};
inline constexpr std::array<uint32_t, 4> kBpcAlphaBits = {1u, 4u, 6u, 8u};

}

class Msm8255PixelFormat : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    PlaneLayout Decode(uint32_t format, uint32_t unpack, const char* unit, uint32_t index);
};

}
