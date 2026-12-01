#pragma once

#include "../external_device_clock.h"
#include <cerfcore/core/service.h>

#include <cstdint>
#include <functional>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329Inquiry : public Service {
public:
    using Service::Service;

    static constexpr size_t kParamBytes = 5u;

    bool ShouldRegister() override;
    void OnReady() override;

    void    SetCompleteListener(std::function<void()> listener);
    uint8_t Start(const uint8_t* params);
    uint8_t Cancel();
    void    Stop();

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void Complete();

    ExternalDeviceClock::Timer* done_ = nullptr;
    std::function<void()>       on_complete_;
    bool                        active_ = false;
};

}
