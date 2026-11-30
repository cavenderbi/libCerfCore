#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "../../peripherals/broadcom_bcm4329/broadcom_bcm4329.h"
#include "../../socs/msm8255/msm8255_gpio_bus.h"
#include "../../socs/msm8255/msm8255_pmapp_remote_server.h"
#include "../../socs/msm8255/msm8255_uart_dm1.h"
#include "nokia_sea_ray_family_id.h"

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kBtEnableGpios[BroadcomBcm4329::kEnableInputCount] = {75u, 148u};
constexpr uint32_t kBtSupplyVreg                                     = 8u;

class NokiaSeaRayBluetooth : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    void OnReady() override {
        auto& uart = emu_.Get<Msm8255UartDm1>();
        auto& chip = emu_.Get<BroadcomBcm4329>();
        chip.BindUart(uart);
        uart.SetEndpoint(&chip);
        emu_.Get<Msm8255PmappRemoteServer>().AddVregListener(
            kBtSupplyVreg, [this](bool on) { emu_.Get<BroadcomBcm4329>().SetSupply(on); });
        for (uint32_t i = 0; i < BroadcomBcm4329::kEnableInputCount; ++i) {
            emu_.Get<Msm8255GpioBus>().AddOutputListener(kBtEnableGpios[i], [this, i](Msm8255GpioOutput level) {
                emu_.Get<BroadcomBcm4329>().SetEnableInput(i, level == Msm8255GpioOutput::kHigh);
            });
        }
    }
};

}

REGISTER_SERVICE(NokiaSeaRayBluetooth);

}
