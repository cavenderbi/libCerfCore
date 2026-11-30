#include "../../socs/msm8255/msm8255_hw_platform.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kPlatformType    = 2u;
constexpr uint32_t kPlatformVersion = 0x00010000u;

class NokiaSeaRayHwPlatform : public Msm8255HwPlatform {
public:
    using Msm8255HwPlatform::Msm8255HwPlatform;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    uint32_t PlatformType() const override { return kPlatformType; }
    uint32_t PlatformVersion() const override { return kPlatformVersion; }
};

}

REGISTER_SERVICE_AS(NokiaSeaRayHwPlatform, Msm8255HwPlatform);

}
