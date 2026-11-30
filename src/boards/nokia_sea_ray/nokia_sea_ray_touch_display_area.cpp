#include "../../peripherals/atmel_maxtouch/maxtouch_display_area.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

namespace cerfcore {

namespace {

constexpr MaxTouchDisplayArea::Area kArea{480u, 864u, 480u, 800u};

class NokiaSeaRayTouchDisplayArea : public MaxTouchDisplayArea {
public:
    using MaxTouchDisplayArea::MaxTouchDisplayArea;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    Area DisplayArea() const override { return kArea; }
};

}

REGISTER_SERVICE_AS(NokiaSeaRayTouchDisplayArea, MaxTouchDisplayArea);

}
