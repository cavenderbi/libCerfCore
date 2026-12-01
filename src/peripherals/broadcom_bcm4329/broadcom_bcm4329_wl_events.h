#pragma once

#include "../../net/mac_address.h"
#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

struct BroadcomBcm4329WlEvent {
    uint32_t               type      = 0u;
    uint16_t               flags     = 0u;
    uint32_t               status    = 0u;
    uint32_t               reason    = 0u;
    uint32_t               auth_type = 0u;
    cerf::inet::MacAddress addr{};
    std::vector<uint8_t>   data{};
};

class BroadcomBcm4329WlEvents : public Service {
public:
    using Service::Service;

    static constexpr uint32_t kSetSsid       = 0u;
    static constexpr uint32_t kAuth          = 3u;
    static constexpr uint32_t kAssoc         = 7u;
    static constexpr uint32_t kDisassoc      = 11u;
    static constexpr uint32_t kNdisLink      = 18u;
    static constexpr uint32_t kScanComplete  = 26u;
    static constexpr uint32_t kResetComplete = 35u;
    static constexpr uint32_t kJoinStart     = 36u;
    static constexpr uint32_t kAssocStart    = 38u;

    static constexpr uint16_t kFlagLink           = 1u;
    static constexpr uint32_t kStatusFail         = 1u;
    static constexpr uint32_t kStatusNoNetworks   = 3u;
    static constexpr uint32_t kStatusAbort        = 4u;

    bool ShouldRegister() override;

    void Reset();

    std::vector<uint8_t> Mask() const;
    bool SetMask(const std::vector<uint8_t>& mask);

    void Post(const BroadcomBcm4329WlEvent& event);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    bool Enabled(uint32_t type) const;

    std::array<uint8_t, 16> mask_{};
};

}
