#pragma once

#include "broadcom_bcm4329_wl_settings.h"

#include "../../net/mac_address.h"
#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329ArpAgent : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void Reset();

    std::optional<BroadcomBcm4329WlReply> GetIovar(const std::string& name, uint32_t out_len) const;
    std::optional<BroadcomBcm4329WlReply> SetIovar(const std::string& name, const std::vector<uint8_t>& value);

    bool ReceiveConsumes(const std::vector<uint8_t>& mpdu);
    void Transmit(const uint8_t* frame, uint32_t bytes);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    using Ip  = std::array<uint8_t, cerf::inet::kIpv4AddrSize>;
    using Mac = cerf::inet::MacAddress;

    struct Peer {
        Ip       ip{};
        Mac      mac{};
        uint32_t age = 0u;
    };

    const uint8_t* FindArp(const uint8_t* data, uint32_t bytes, bool received) const;
    uint32_t Classify(const uint8_t* arp) const;
    bool     ReceivedRequestConsumed(const uint8_t* arp, uint32_t kind);
    bool     ReceivedReplyConsumed(const uint8_t* arp, uint32_t kind);
    bool     HostIp(const uint8_t* ip) const;
    bool     KnownPeer(const uint8_t* ip) const;
    bool     UpdatePeerMac(const uint8_t* arp);
    void     SnoopPeer(const uint8_t* ip, const uint8_t* mac);
    int32_t  LearnHost(const uint8_t* ip, const uint8_t* mac);
    void     ReplyForHost(const uint8_t* arp);
    BroadcomBcm4329WlReply AddHostIp(const std::vector<uint8_t>& value);
    void     Age();
    uint32_t Word(const std::string& name, const std::vector<uint8_t>& value) const;

    [[noreturn]] void Unmodeled(const char* what, uint32_t value) const;

    uint32_t            mode_     = 0u;
    uint32_t            enable_   = 0u;
    uint32_t            peer_age_ = 0u;
    Mac                 agent_mac_{};
    std::array<Ip, 8>   host_ips_{};
    std::array<Peer, 16> peers_{};
};

}
