#pragma once

#include <cerfcore/host/device_buttons.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace cerfcore {

constexpr uint16_t NokiaSeaRayTouchKeyCentre(uint16_t low, uint16_t high) {
    return static_cast<uint16_t>((low + high) / 2u);
}

inline constexpr uint16_t kNokiaSeaRayTouchKeyY = NokiaSeaRayTouchKeyCentre(810u, 864u);

inline constexpr std::array<DeviceTouchZone, 3> kNokiaSeaRayTouchKeys = {{
    {"back", "Back", NokiaSeaRayTouchKeyCentre(0u, 137u), kNokiaSeaRayTouchKeyY},
    {"start", "Start", NokiaSeaRayTouchKeyCentre(203u, 275u), kNokiaSeaRayTouchKeyY},
    {"search", "Search", NokiaSeaRayTouchKeyCentre(341u, 480u), kNokiaSeaRayTouchKeyY},
}};

inline constexpr uint32_t kNokiaSeaRayTouchKeyCodeBase = 0x00020000u;

constexpr uint32_t NokiaSeaRayTouchKeyCode(size_t index) {
    return kNokiaSeaRayTouchKeyCodeBase + static_cast<uint32_t>(index);
}

}
