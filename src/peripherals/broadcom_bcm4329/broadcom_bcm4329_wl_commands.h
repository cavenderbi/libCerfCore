#pragma once

#include "broadcom_bcm4329_wl_settings.h"

#include "../../net/mac_address.h"
#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329WlCommands : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Boot(const std::vector<std::string>& nvram_vars);

    std::vector<uint8_t> Control(const uint8_t* payload, uint32_t bytes);

    void SetCurrentMac(const cerf::inet::MacAddress& mac);
    cerf::inet::MacAddress CurrentMac() const;
    std::vector<uint8_t> CurrentRates() const;
    uint32_t LinkRate() const;
    uint32_t PhyType() const;

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    using Reply = BroadcomBcm4329WlReply;

    struct Request {
        uint32_t cmd = 0u;
        uint32_t flags = 0u;
        bool     set = false;
        std::vector<uint8_t> data;
        uint32_t out_len = 0u;
        std::string iovar;
        std::vector<uint8_t> value;
    };

    Request MakeRequest(uint32_t cmd, uint32_t out_len, uint32_t flags, std::vector<uint8_t> data) const;
    std::vector<uint8_t> OidControl(const Request& request);
    std::vector<uint8_t> Response(const Request& request, uint32_t len, uint32_t status,
                                  const std::vector<uint8_t>& payload) const;
    Reply Execute(const Request& request);
    Reply GetIovar(const Request& request);
    Reply SetIovar(const Request& request);
    Reply Unsupported(const Request& request) const;
    uint32_t ValueWord(const Request& request) const;
    std::vector<uint8_t> RevInfo() const;
    uint32_t NvramNumber(const char* name) const;
    bool ParseMac(const std::string& var);

    [[noreturn]] void Unmodeled(const Request& request) const;

    std::vector<std::string>        nvram_;
    cerf::inet::MacAddress          mac_{};
    cerf::inet::MacAddress          perm_mac_{};
};

}
