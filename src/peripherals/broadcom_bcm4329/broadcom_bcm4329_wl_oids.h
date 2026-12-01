#pragma once

#include "broadcom_bcm4329_ndis_object.h"

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329WlOids : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Reset();

    bool IsOid(uint32_t cmd) const;
    std::optional<uint32_t> PrivateCommand(uint32_t oid) const;

    std::optional<BroadcomBcm4329OidReply> Query(uint32_t oid, uint32_t out_len) const;
    std::optional<BroadcomBcm4329OidReply> Set(uint32_t oid, const std::vector<uint8_t>& in);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    BroadcomBcm4329OidReply ResetRequest(const std::vector<uint8_t>& in);
    BroadcomBcm4329OidReply SetOperationMode(const std::vector<uint8_t>& in);
    BroadcomBcm4329OidReply SetDesiredBssType(const std::vector<uint8_t>& in);
    BroadcomBcm4329OidReply SetDesiredSsidList(const std::vector<uint8_t>& in);
    BroadcomBcm4329OidReply SetExcludedMacList(const std::vector<uint8_t>& in);
    void SetInfra(uint32_t infra);
    void MibDefaults();
    std::vector<uint8_t> Statistics() const;
    void Copy(uint8_t* dst, uint32_t bytes, const std::vector<uint8_t>& in, uint32_t oid) const;

    uint16_t                 chanspec_ = 0u;
    std::array<uint8_t, 64>  oid_phy_{};
    std::array<uint8_t, 4>   phy_state_{};
    uint32_t                 current_phy_id_ = 0u;
    uint32_t                 desired_infra_ = 1u;
    uint32_t                 operation_mode_ = 0u;
    uint32_t                 desired_ssid_length_ = 0u;
    std::array<uint8_t, 32>  desired_ssid_{};
};

}
