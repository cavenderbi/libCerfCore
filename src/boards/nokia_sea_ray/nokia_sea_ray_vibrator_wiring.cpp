#include "../../core/board_parts.h"
#include "../../peripherals/qualcomm_pm8058/pm8058_gpio.h"
#include "../../peripherals/ti_drv8601/ti_drv8601.h"
#include "../../peripherals/ti_drv8601/ti_drv8601_part_id.h"
#include "../../peripherals/ti_drv8601/ti_drv8601_wiring.h"
#include "../../socs/msm8255/msm8255_gpio_bus.h"
#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

#include <atomic>
#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kEnableGpio  = 146u;
constexpr uint32_t kInputPmGpio = 25u;

class NokiaSeaRayVibratorWiring : public TiDrv8601Wiring {
public:
    using TiDrv8601Wiring::TiDrv8601Wiring;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay &&
               emu_.Get<BoardParts>().Has(PartId::TiDrv8601);
    }

    void OnReady() override {
        driver_ = &emu_.Get<TiDrv8601>();
        emu_.Get<Msm8255GpioBus>().AddOutputListener(kEnableGpio, [this](Msm8255GpioOutput out) {
            enable_high_.store(out == Msm8255GpioOutput::kHigh, std::memory_order_release);
            driver_->InputsChanged();
        });
        emu_.Get<Pm8058Gpio>().AddConfigListener([this] { driver_->InputsChanged(); });
    }

    bool EnableHigh() const override { return enable_high_.load(std::memory_order_acquire); }

    bool InputDriven() const override { return emu_.Get<Pm8058Gpio>().DrivesOutput(kInputPmGpio); }

private:
    TiDrv8601*        driver_ = nullptr;
    std::atomic<bool> enable_high_{false};
};

}

REGISTER_SERVICE_AS(NokiaSeaRayVibratorWiring, TiDrv8601Wiring);

}
