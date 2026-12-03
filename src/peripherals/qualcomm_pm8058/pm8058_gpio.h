#pragma once

#include <cerfcore/core/callback_list.h>
#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class StateWriter;
class StateReader;

class Pm8058Gpio : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    /* Linux include/linux/mfd/pm8058.h PM8058_NUM_GPIO_IRQS 40, and
       drivers/mfd/pm8058-core.c REG_GPIO_CTRL(x) (0x0150 + (x)). */
    static constexpr uint32_t kGpios   = 40u;
    static constexpr uint16_t kRegBase = 0x0150u;

    /* Linux drivers/mfd/pm8058-core.c pm8058_gpio_mux_cfg writes bank[6]. */
    static constexpr uint32_t kBanks = 6u;

    static constexpr uint32_t kFirstIrq = 192u;

    enum class PinDrive : uint8_t { kUnknown, kNone, kLow, kHigh };
    enum class PinInput : uint8_t { kUnknown, kPullUp, kPullDown, kFloating };

    static bool Owns(uint16_t reg) {
        return reg >= kRegBase && reg < kRegBase + kGpios;
    }

    uint8_t ReadReg(uint16_t reg);
    void    WriteReg(uint16_t reg, uint8_t value);

    bool     DrivesOutput(uint32_t gpio) const;
    PinDrive Drive(uint32_t gpio) const;
    PinInput Input(uint32_t gpio) const;
    bool     Inverted(uint32_t gpio) const;
    void AddConfigListener(CallbackList<>::Callback listener) { config_listeners_.Add(std::move(listener)); }

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void    Reset();
    uint8_t Mode(uint32_t gpio) const;
    bool    Written(uint32_t gpio, uint8_t banks) const;
    bool    Tristated(uint32_t gpio) const;
    bool    ModeEnabled(uint32_t gpio) const;
    bool    GpioFunction(uint32_t gpio) const;
    bool    Active(uint32_t gpio) const;

    uint8_t        bank_data_[kGpios][kBanks] = {};
    uint8_t        read_bank_[kGpios]         = {};
    uint8_t        written_[kGpios]           = {};
    CallbackList<> config_listeners_;
};

}
