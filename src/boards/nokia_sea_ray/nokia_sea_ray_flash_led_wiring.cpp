#include "../../core/board_parts.h"
#include "../../peripherals/national_semiconductor_lm3555/national_semiconductor_lm3555.h"
#include "../../peripherals/national_semiconductor_lm3555/national_semiconductor_lm3555_part_id.h"
#include "../../peripherals/national_semiconductor_lm3555/national_semiconductor_lm3555_wiring.h"
#include "../../socs/msm8255/msm8255_gpio_bus.h"
#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

#include <atomic>
#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kTorchGpio = 33u;
constexpr uint32_t kFlashLeds = 2u;

class NokiaSeaRayFlashLedWiring : public NationalSemiconductorLm3555Wiring {
public:
    using NationalSemiconductorLm3555Wiring::NationalSemiconductorLm3555Wiring;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay &&
               emu_.Get<BoardParts>().Has(PartId::NationalSemiconductorLm3555);
    }

    void OnReady() override {
        driver_ = &emu_.Get<NationalSemiconductorLm3555>();
        emu_.Get<Msm8255GpioBus>().AddOutputListener(kTorchGpio, [this](Msm8255GpioOutput out) {
            torch_high_.store(out == Msm8255GpioOutput::kHigh, std::memory_order_release);
            driver_->InputsChanged();
        });
    }

    bool     TorchHigh() const override { return torch_high_.load(std::memory_order_acquire); }
    bool     StrobeHigh() const override { return false; }
    uint32_t SeriesLeds() const override { return kFlashLeds; }
    bool     LightIndicator(bool) override { return false; }

private:
    NationalSemiconductorLm3555* driver_ = nullptr;
    std::atomic<bool>            torch_high_{false};
};

}

REGISTER_SERVICE_AS(NokiaSeaRayFlashLedWiring, NationalSemiconductorLm3555Wiring);

}
