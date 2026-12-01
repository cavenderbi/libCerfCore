#pragma once

#include <cerfcore/core/service.h>
#include "../external_device_clock.h"

#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329ChipCommon : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t Read(uint32_t offset) const;
    void Write(uint32_t offset, uint32_t value);

    void PowerOnReset();
    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void SetWatchdog(uint32_t ticks);
    uint32_t WatchdogTicksLeft() const;
    void WatchdogExpired();
    [[noreturn]] void Unmodeled(const char* what, uint32_t offset, uint32_t value) const;

    uint32_t gpio_pull_up_   = 0u;
    uint32_t gpio_pull_down_ = 0u;
    ExternalDeviceClock::Timer* watchdog_ = nullptr;
    bool    watchdog_armed_   = false;
    int64_t watchdog_due_ns_  = 0;
    int64_t restored_left_ns_ = 0;
};

}
