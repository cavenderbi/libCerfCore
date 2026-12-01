#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329Dongle : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Start();
    void Stop();

    void Function2Enabled(bool enabled);
    void HostMailbox(uint32_t bits);

    bool FirmwareCarriesName(const std::string& name) const;
    uint8_t BdcVersion() const;
    uint32_t PrivateOidCount() const;
    uint32_t BssInfoVersion() const;
    uint32_t BssInfoBytes() const;

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    std::vector<std::string> NvramVars() const;
    uint32_t IdentifyBuild() const;

    [[noreturn]] void Unmodeled(const char* what, uint32_t value) const;

    bool running_ = false;
    uint32_t build_ = 0u;
};

}
