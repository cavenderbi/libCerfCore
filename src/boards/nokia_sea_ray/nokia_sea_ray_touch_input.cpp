#include "../../peripherals/atmel_maxtouch/maxtouch_touchscreen.h"
#include "../../peripherals/touch/host_pen_target_touch_input.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

namespace cerfcore {

namespace {

class NokiaSeaRayTouchInput : public HostPenTargetTouchInput {
public:
    using HostPenTargetTouchInput::HostPenTargetTouchInput;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

protected:
    HostPenTarget& Target() override { return emu_.Get<MaxTouchTouchscreen>(); }
};

}

REGISTER_SERVICE_AS(NokiaSeaRayTouchInput, TouchInput);

}
