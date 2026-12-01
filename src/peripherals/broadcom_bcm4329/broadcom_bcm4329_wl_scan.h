#pragma once

#include "broadcom_bcm4329_wl_settings.h"

#include "../external_device_clock.h"
#include <cerfcore/core/service.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329WlScan : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void Reset();
    void Stop();
    void Abort();
    bool Scanning() const;

    bool HandlesIovar(const std::string& name) const;
    BroadcomBcm4329WlReply Set(const std::string& name, const std::vector<uint8_t>& value);
    BroadcomBcm4329WlReply Get(const std::string& name, const std::vector<uint8_t>& value);
    std::vector<uint8_t> BssInfo() const;

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    BroadcomBcm4329WlReply StartIscan(const std::vector<uint8_t>& value);
    BroadcomBcm4329WlReply Results(const std::vector<uint8_t>& value);
    bool    SsidMatches(const std::vector<uint8_t>& value, uint32_t offset) const;
    bool    AccessPointMatches(const std::vector<uint8_t>& value) const;
    int64_t DurationNs(const std::vector<uint8_t>& value) const;
    void    Complete();
    void    End(uint32_t results_status);

    [[noreturn]] void Unmodeled(const char* what, uint32_t value) const;

    ExternalDeviceClock::Timer* done_           = nullptr;
    bool                        scanning_       = false;
    bool                        results_pending_ = false;
    bool                        found_          = false;
    uint32_t                    results_status_ = 0u;
};

}
