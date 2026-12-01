#pragma once

#include "broadcom_bcm4329_ndis_object.h"
#include "broadcom_bcm4329_wl_settings.h"

#include "../../net/mac_address.h"
#include <cerfcore/core/service.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329WlJoin : public Service {
public:
    using Service::Service;

    using MacAddress = cerf::inet::MacAddress;

    bool ShouldRegister() override;

    void Reset();

    void SetMacFilter(uint32_t mode, std::vector<MacAddress> list);

    BroadcomBcm4329OidReply Connect(uint32_t infra, const std::vector<uint8_t>& ssid);
    BroadcomBcm4329OidReply Disconnect();
    void SoftReset();
    void Disassociate();
    void EndConnect();
    bool Associated() const;
    MacAddress CurrentBssid() const;
    uint64_t BeaconTimestamp() const;
    std::optional<BroadcomBcm4329WlReply> GetIovar(const std::string& name, uint32_t out_len) const;

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void Join(const std::vector<uint8_t>& ssid);
    bool AccessPointMatches(const std::vector<uint8_t>& ssid) const;
    bool MacAllowed(const MacAddress& bssid) const;
    bool EncryptionMatches() const;
    std::vector<uint8_t> RequestElements() const;
    std::vector<uint8_t> AssocInfo() const;
    [[noreturn]] void Unmodeled(const char* what, uint32_t value) const;

    uint32_t                mac_mode_ = 0u;
    std::vector<MacAddress> mac_list_;
    bool                    connect_pending_ = false;
    bool                    associated_      = false;
    MacAddress              bssid_{};
    uint64_t                beacon_timestamp_ = 0u;
};

}
