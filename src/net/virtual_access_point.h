#pragma once

#include <cerfcore/core/service.h>
#include "mac_address.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class VirtualAccessPoint : public Service {
public:
    using Service::Service;

    std::string            Ssid() const;
    cerf::inet::MacAddress Bssid() const;
    uint8_t                Channel() const;
    uint16_t               BeaconPeriodTu() const;
    uint8_t                DtimPeriod() const;
    uint16_t               Capability() const;
    std::vector<uint8_t>   Rates() const;
    int16_t                SignalDbm() const;
    int8_t                 NoiseDbm() const;

    std::vector<uint8_t> InformationElements() const;
    std::vector<uint8_t> AssociationResponseElements() const;
    uint16_t             AssociationId() const;
    uint64_t             TimestampUs() const;

    std::vector<uint8_t> SsidElement(const std::string& ssid) const;
    std::vector<uint8_t> SupportedRatesElement(const std::vector<uint8_t>& rates) const;
    std::vector<uint8_t> ExtendedRatesElement(const std::vector<uint8_t>& rates) const;

    std::vector<uint8_t> DownlinkFrame(const std::vector<uint8_t>& ethernet);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    uint16_t sequence_ = 0u;
};

}
