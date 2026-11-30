#include "../../peripherals/atmel_maxtouch/maxtouch_wiring.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint8_t kTouchControllerAddress = 0x4Bu;

class NokiaSeaRayTouchWiring : public MaxTouchWiring {
public:
    using MaxTouchWiring::MaxTouchWiring;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    uint8_t DeviceAddress() const override { return kTouchControllerAddress; }
    bool    XLinesFollowSurfaceY() const override { return true; }
};

}

REGISTER_SERVICE_AS(NokiaSeaRayTouchWiring, MaxTouchWiring);

}
