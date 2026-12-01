#pragma once

#include "broadcom_bcm4329_ndis_object.h"

#include "../../net/mac_address.h"
#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329WlKeys : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Reset();
    void ResetDefaultKeyId();

    std::optional<BroadcomBcm4329OidReply> Set(uint32_t oid, const std::vector<uint8_t>& in, uint32_t infra);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    static constexpr uint32_t kDefaultKeys = 4u;
    static constexpr uint32_t kKeyBytes    = 32u;

    struct DefaultKey {
        uint8_t                         present = 0u;
        uint32_t                        length  = 0u;
        std::array<uint8_t, kKeyBytes>  data{};
        cerf::inet::MacAddress          peer{};
    };

    BroadcomBcm4329OidReply SetDefaultKeyId(const std::vector<uint8_t>& in);
    BroadcomBcm4329OidReply SetDefaultKey(const std::vector<uint8_t>& in, uint32_t infra);
    void SelectPrimary(uint32_t index);
    [[noreturn]] void Unmodeled(const char* what, uint32_t value) const;

    std::array<DefaultKey, kDefaultKeys> keys_{};
    uint32_t default_key_id_ = 0u;
    int32_t  primary_        = -1;
};

}
