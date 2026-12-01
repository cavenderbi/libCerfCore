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

class BroadcomBcm4329WlSecurity : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Reset();
    void Defaults(uint32_t infra);

    std::optional<BroadcomBcm4329OidReply> Query(uint32_t oid, uint32_t out_len) const;
    std::optional<BroadcomBcm4329OidReply> Set(uint32_t oid, const std::vector<uint8_t>& in, uint32_t infra);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    std::optional<BroadcomBcm4329OidReply> CheckList(const std::vector<uint8_t>& in) const;
    BroadcomBcm4329OidReply SetAuthAlgorithm(const std::vector<uint8_t>& in, uint32_t infra);
    BroadcomBcm4329OidReply SetUnicastCipher(const std::vector<uint8_t>& in, uint32_t infra);
    BroadcomBcm4329OidReply SetMulticastCiphers(const std::vector<uint8_t>& in);
    BroadcomBcm4329OidReply SetPrivacyExemption(const std::vector<uint8_t>& in);
    static uint8_t WepCipherBit(uint32_t cipher);
    void Ciphers(uint32_t wpa_auth, uint32_t infra);
    uint32_t UnicastCipher() const;
    std::vector<uint32_t> MulticastCiphers() const;

    uint32_t auth_algorithm_ = 0u;
    uint32_t group_ciphers_  = 0u;
    uint8_t  wep_ciphers_    = 0u;
    std::array<uint16_t, 3> exemption_{};
};

}
