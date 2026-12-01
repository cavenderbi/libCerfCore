#include "../../core/board_parts.h"
#include "../../peripherals/broadcom_bcm4329/broadcom_bcm4329_wifi_part_id.h"
#include "../../peripherals/broadcom_bcm4329/broadcom_bcm4329_wlan.h"
#include "../../peripherals/broadcom_bcm4329/broadcom_bcm4329_wlan_wiring.h"
#include "../../socs/msm8255/msm8255_gpio_bus.h"
#include "../../socs/msm8255/msm8255_pmapp_remote_server.h"
#include "../../socs/msm8255/msm8255_sdcc_slots.h"
#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kWlanEnableGpios[BroadcomBcm4329Wlan::kEnableInputCount] = {31u, 149u};
constexpr uint32_t kWlanSupplyVregs[BroadcomBcm4329Wlan::kSupplyCount]      = {8u};

class NokiaSeaRayWlanWiring : public BroadcomBcm4329WlanWiring {
public:
    using BroadcomBcm4329WlanWiring::BroadcomBcm4329WlanWiring;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay &&
               emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
    }

    void OnReady() override {
        for (uint32_t i = 0; i < BroadcomBcm4329Wlan::kEnableInputCount; ++i) {
            emu_.Get<Msm8255GpioBus>().AddOutputListener(
                kWlanEnableGpios[i], [this, i](Msm8255GpioOutput level) {
                    emu_.Get<BroadcomBcm4329Wlan>().SetEnableInput(i, level == Msm8255GpioOutput::kHigh);
                });
        }
        for (uint32_t i = 0; i < BroadcomBcm4329Wlan::kSupplyCount; ++i) {
            emu_.Get<Msm8255PmappRemoteServer>().AddVregListener(
                kWlanSupplyVregs[i], [this, i](bool on) { emu_.Get<BroadcomBcm4329Wlan>().SetSupply(i, on); });
        }
    }

    uint32_t SlotIndex() const override { return cerf_msm8255_sdcc_detail::kSdc3SlotIndex; }
};

}

REGISTER_SERVICE_AS(NokiaSeaRayWlanWiring, BroadcomBcm4329WlanWiring);

}
