#include "../../peripherals/atmel_maxtouch/maxtouch_touchscreen.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/host/device_buttons.h>
#include "nokia_sea_ray_family_id.h"
#include "nokia_sea_ray_touch_keys.h"

#include <cstdint>
#include <vector>

namespace cerfcore {

namespace {

class NokiaSeaRayDeviceButtons : public DeviceButtons {
public:
    using DeviceButtons::DeviceButtons;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    std::vector<ButtonSpec> BoardButtons() override {
        return TouchZoneButtons(
            kNokiaSeaRayTouchKeys,
            [this](uint16_t x, uint16_t y) { emu_.Get<MaxTouchTouchscreen>().PressTouchSpace(x, y); },
            [this](uint16_t, uint16_t) { emu_.Get<MaxTouchTouchscreen>().ReleaseTouchSpace(); });
    }
};

}

REGISTER_SERVICE_AS(NokiaSeaRayDeviceButtons, DeviceButtons);

}
