#include "broadcom_bcm4329_arp_agent.h"

#include "broadcom_bcm4329_radio.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_commands.h"

#include "../../core/board_parts.h"
#include "../../net/dot11_frame.h"
#include "../../net/network_backend.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

using namespace cerf::inet;

namespace {

constexpr char kArpOffloadEnable[] = "arpoe";
constexpr char kArpMode[]          = "arp_ol";
constexpr char kArpPeerAge[]       = "arp_peerage";
constexpr char kArpTableClear[]    = "arp_table_clear";
constexpr char kArpHostIp[]        = "arp_hostip";
constexpr char kArpHostIpClear[]   = "arp_hostip_clear";
constexpr char kArpStats[]         = "arp_stats";
constexpr char kArpStatsClear[]    = "arp_stats_clear";

constexpr uint32_t kModeAgent         = 0x1u;
constexpr uint32_t kModeSnoop         = 0x2u;
constexpr uint32_t kModeHostAutoReply = 0x4u;
constexpr uint32_t kModePeerAutoReply = 0x8u;
constexpr uint32_t kDefaultPeerAge    = 1200u;

constexpr uint32_t kSpaInPeers = 8u;
constexpr uint32_t kTpaInPeers = 4u;
constexpr uint32_t kSpaIsHost  = 2u;
constexpr uint32_t kTpaIsHost  = 1u;

constexpr uint16_t kLengthTypeLimit  = 0x0600u;
constexpr uint16_t kVlanType         = 0x8100u;
constexpr size_t   kVlanTagBytes     = 4u;
constexpr size_t   kEthTypeBytes     = 2u;
constexpr uint16_t kOpRequest      = 1u;
constexpr uint16_t kOpReply        = 2u;
constexpr uint8_t  kLinkLocal0     = 169u;
constexpr uint8_t  kLinkLocal1     = 254u;

constexpr int32_t kBcmeBufTooShort = -14;
constexpr int32_t kBcmeNoResource  = -22;
constexpr int32_t kBcmeUnsupported = -23;

template <size_t N>
bool AllBytes(const uint8_t* p, uint8_t b) {
    return std::all_of(p, p + N, [b](uint8_t x) { return x == b; });
}

template <size_t N>
bool Invalid(const uint8_t* p) {
    return AllBytes<N>(p, 0x00u) || AllBytes<N>(p, 0xFFu);
}

}

bool BroadcomBcm4329ArpAgent::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329ArpAgent::OnReady() {
    Reset();
    emu_.Get<BroadcomBcm4329Radio>().AddWatchdogListener([this] { Age(); });
}

void BroadcomBcm4329ArpAgent::Reset() {
    mode_      = 0u;
    enable_    = 0u;
    peer_age_  = kDefaultPeerAge;
    agent_mac_ = {};
    host_ips_  = {};
    peers_     = {};
}

std::optional<BroadcomBcm4329WlReply> BroadcomBcm4329ArpAgent::GetIovar(const std::string& name, uint32_t out_len) const {
    if (name == kArpMode) return BroadcomBcm4329WlReply{0, cerf::le::Bytes32(mode_)};
    if (name == kArpPeerAge) return BroadcomBcm4329WlReply{0, cerf::le::Bytes32(peer_age_)};
    if (name == kArpHostIp) {
        std::vector<uint8_t> out;
        uint32_t left = out_len;
        for (const Ip& ip : host_ips_) {
            if (AllBytes<kIpv4AddrSize>(ip.data(), 0x00u)) continue;
            if (left < 4u) return BroadcomBcm4329WlReply{kBcmeBufTooShort, {}};
            out.insert(out.end(), ip.begin(), ip.end());
            left -= 4u;
        }
        if (left < 4u) return BroadcomBcm4329WlReply{kBcmeBufTooShort, {}};
        out.insert(out.end(), 4u, uint8_t{0});
        return BroadcomBcm4329WlReply{0, out};
    }
    if (name == kArpTableClear || name == kArpHostIpClear || name == kArpStats || name == kArpStatsClear) {
        return BroadcomBcm4329WlReply{kBcmeUnsupported, {}};
    }
    return std::nullopt;
}

std::optional<BroadcomBcm4329WlReply> BroadcomBcm4329ArpAgent::SetIovar(const std::string& name,
                                                                         const std::vector<uint8_t>& value) {
    if (name == kArpOffloadEnable) {
        enable_ = Word(name, value);
    } else if (name == kArpMode) {
        mode_ = Word(name, value);
    } else if (name == kArpPeerAge) {
        peer_age_ = Word(name, value);
    } else if (name == kArpTableClear) {
        peers_ = {};
    } else if (name == kArpHostIp) {
        return AddHostIp(value);
    } else if (name == kArpHostIpClear) {
        host_ips_ = {};
    } else if (name == kArpStats || name == kArpStatsClear) {
        return BroadcomBcm4329WlReply{kBcmeUnsupported, {}};
    } else {
        return std::nullopt;
    }
    LOG(Periph, "broadcom bcm4329 arp: %s set, mode 0x%X enable %u\n", name.c_str(), mode_, enable_);
    return BroadcomBcm4329WlReply{0, {}};
}

BroadcomBcm4329WlReply BroadcomBcm4329ArpAgent::AddHostIp(const std::vector<uint8_t>& value) {
    if (value.size() < 4u) return {kBcmeBufTooShort, {}};
    if (AllBytes<kEthMacSize>(agent_mac_.data(), 0x00u)) agent_mac_ = emu_.Get<BroadcomBcm4329WlCommands>().CurrentMac();
    for (Ip& ip : host_ips_) {
        if (!AllBytes<kIpv4AddrSize>(ip.data(), 0x00u)) continue;
        std::copy_n(value.begin(), ip.size(), ip.begin());
        return {0, {}};
    }
    return {kBcmeNoResource, {}};
}

bool BroadcomBcm4329ArpAgent::ReceiveConsumes(const std::vector<uint8_t>& mpdu) {
    if (enable_ == 0u || (mode_ & kModeAgent) == 0u) return false;
    const uint8_t* arp = FindArp(mpdu.data(), static_cast<uint32_t>(mpdu.size()), true);
    if (arp == nullptr) return false;
    const uint32_t kind = Classify(arp);
    const uint16_t op   = cerf::be::U16(arp, kArpOffOper);
    bool consumed = false;
    if (op == kOpRequest) consumed = ReceivedRequestConsumed(arp, kind);
    if (op == kOpReply) consumed = ReceivedReplyConsumed(arp, kind);
    if (consumed) LOG(Periph, "broadcom bcm4329 arp: received op %u kind %u kept from the host\n", op, kind);
    return consumed;
}

bool BroadcomBcm4329ArpAgent::ReceivedRequestConsumed(const uint8_t* arp, uint32_t kind) {
    if (AllBytes<kEthMacSize>(agent_mac_.data(), 0x00u) || AllBytes<kIpv4AddrSize>(arp + kArpOffSenderIp, 0x00u)) return false;
    switch (kind) {
    case 0u:
        SnoopPeer(arp + kArpOffSenderIp, arp + kArpOffSenderMac);
        return false;
    case kTpaIsHost:
        SnoopPeer(arp + kArpOffSenderIp, arp + kArpOffSenderMac);
        if ((mode_ & kModePeerAutoReply) != 0u) ReplyForHost(arp);
        return false;
    case kTpaInPeers:
        return true;
    case kSpaInPeers:
    case kSpaInPeers | kTpaInPeers:
        if (UpdatePeerMac(arp)) return false;
        return !std::equal(arp + kArpOffSenderIp, arp + kArpOffSenderIp + kIpv4AddrSize, arp + kArpOffTargetIp);
    case kSpaInPeers | kTpaIsHost:
        if (UpdatePeerMac(arp) || (mode_ & kModePeerAutoReply) == 0u) return false;
        ReplyForHost(arp);
        return true;
    default:
        return false;
    }
}

bool BroadcomBcm4329ArpAgent::ReceivedReplyConsumed(const uint8_t* arp, uint32_t kind) {
    switch (kind) {
    case 0u:
        return arp[kArpOffSenderIp] == kLinkLocal0 && arp[kArpOffSenderIp + 1] == kLinkLocal1;
    case kTpaIsHost:
        if (std::equal(agent_mac_.begin(), agent_mac_.end(), arp + kArpOffTargetMac)) SnoopPeer(arp + kArpOffSenderIp, arp + kArpOffSenderMac);
        return false;
    case kSpaInPeers:
    case kSpaInPeers | kTpaIsHost:
        if (!UpdatePeerMac(arp)) SnoopPeer(arp + kArpOffSenderIp, arp + kArpOffSenderMac);
        return false;
    case kSpaInPeers | kTpaInPeers:
        return !UpdatePeerMac(arp);
    default:
        return false;
    }
}

void BroadcomBcm4329ArpAgent::Transmit(const uint8_t* frame, uint32_t bytes) {
    if (enable_ == 0u || (mode_ & kModeAgent) == 0u || (mode_ & (kModeSnoop | kModeHostAutoReply)) == 0u) return;
    const uint8_t* arp = FindArp(frame, bytes, false);
    if (arp == nullptr) return;
    const uint32_t kind  = Classify(arp);
    const uint16_t op    = cerf::be::U16(arp, kArpOffOper);
    const bool     snoop = (mode_ & kModeSnoop) != 0u;
    if (op == kOpRequest) {
        if (AllBytes<kIpv4AddrSize>(arp + kArpOffSenderIp, 0x00u)) return;
        if (kind == 0u) {
            if (snoop) LearnHost(arp + kArpOffSenderIp, arp + kArpOffSenderMac);
            return;
        }
        if (kind == kTpaInPeers) {
            if (!snoop || LearnHost(arp + kArpOffSenderIp, arp + kArpOffSenderMac) != 0) return;
        } else if (kind != (kTpaInPeers | kSpaIsHost)) {
            return;
        }
        if ((mode_ & kModeHostAutoReply) != 0u) Unmodeled("reply to the host from the peer table, mode", mode_);
        return;
    }
    if (op != kOpReply) return;
    if (kind == kSpaIsHost) {
        SnoopPeer(arp + kArpOffTargetIp, arp + kArpOffTargetMac);
    } else if (kind == kTpaInPeers) {
        if (snoop) LearnHost(arp + kArpOffSenderIp, arp + kArpOffSenderMac);
    } else if (kind == 0u) {
        if (snoop) LearnHost(arp + kArpOffSenderIp, arp + kArpOffSenderMac);
        SnoopPeer(arp + kArpOffTargetIp, arp + kArpOffTargetMac);
    }
}

const uint8_t* BroadcomBcm4329ArpAgent::FindArp(const uint8_t* data, uint32_t bytes, bool received) const {
    size_t type_at = kDot11OffType;
    if (received) {
        if (bytes < type_at + kEthTypeBytes) return nullptr;
    } else {
        if (bytes < kEthHeaderSize) return nullptr;
        type_at = kEthOffType;
        if (cerf::be::U16(data, kEthOffType) < kLengthTypeLimit) {
            if (bytes < kEthSnapOffType + kEthTypeBytes ||
                !std::equal(std::begin(kRfc1042Header), std::end(kRfc1042Header), data + kEthHeaderSize)) {
                return nullptr;
            }
            type_at = kEthSnapOffType;
        }
    }
    uint16_t type = cerf::be::U16(data, type_at);
    if (type == kVlanType) {
        type_at += kVlanTagBytes;
        if (type_at + kEthTypeBytes > bytes) return nullptr;
        type = cerf::be::U16(data, type_at);
    }
    if (type != kEthTypeArp) return nullptr;
    const size_t arp_at = type_at + kEthTypeBytes;
    if (arp_at > bytes || bytes - arp_at < kArpPacketSize) return nullptr;
    return data + arp_at;
}

uint32_t BroadcomBcm4329ArpAgent::Classify(const uint8_t* arp) const {
    uint32_t kind = 0u;
    if (KnownPeer(arp + kArpOffSenderIp)) kind |= kSpaInPeers;
    if (KnownPeer(arp + kArpOffTargetIp)) kind |= kTpaInPeers;
    if (HostIp(arp + kArpOffSenderIp)) kind |= kSpaIsHost;
    if (HostIp(arp + kArpOffTargetIp)) kind |= kTpaIsHost;
    return kind;
}

bool BroadcomBcm4329ArpAgent::HostIp(const uint8_t* ip) const {
    return std::any_of(host_ips_.begin(), host_ips_.end(),
                       [ip](const Ip& host) { return std::equal(host.begin(), host.end(), ip); });
}

bool BroadcomBcm4329ArpAgent::KnownPeer(const uint8_t* ip) const {
    return std::any_of(peers_.begin(), peers_.end(), [ip](const Peer& peer) {
        return peer.age != 0u && std::equal(peer.ip.begin(), peer.ip.end(), ip);
    });
}

bool BroadcomBcm4329ArpAgent::UpdatePeerMac(const uint8_t* arp) {
    for (Peer& peer : peers_) {
        if (peer.age == 0u || !std::equal(peer.ip.begin(), peer.ip.end(), arp + kArpOffSenderIp)) continue;
        if (std::equal(peer.mac.begin(), peer.mac.end(), arp + kArpOffSenderMac)) continue;
        std::copy_n(arp + kArpOffSenderMac, peer.mac.size(), peer.mac.begin());
        return true;
    }
    return false;
}

void BroadcomBcm4329ArpAgent::SnoopPeer(const uint8_t* ip, const uint8_t* mac) {
    if (Invalid<4>(ip) || Invalid<6>(mac)) return;
    for (Peer& peer : peers_) {
        if (peer.age != 0u && std::equal(peer.mac.begin(), peer.mac.end(), mac) &&
            std::equal(peer.ip.begin(), peer.ip.end(), ip)) {
            peer.age = peer_age_;
            return;
        }
    }
    for (Peer& peer : peers_) {
        if (peer.age != 0u) continue;
        std::copy_n(ip, peer.ip.size(), peer.ip.begin());
        std::copy_n(mac, peer.mac.size(), peer.mac.begin());
        peer.age = peer_age_;
        return;
    }
}

int32_t BroadcomBcm4329ArpAgent::LearnHost(const uint8_t* ip, const uint8_t* mac) {
    if (Invalid<4>(ip) || Invalid<6>(mac)) return -1;
    if (AllBytes<kEthMacSize>(agent_mac_.data(), 0x00u)) {
        std::copy_n(ip, host_ips_[0].size(), host_ips_[0].begin());
        std::copy_n(mac, agent_mac_.size(), agent_mac_.begin());
        return 0;
    }
    if (!std::equal(agent_mac_.begin(), agent_mac_.end(), mac)) return -1;
    if (HostIp(ip)) return 0;
    for (Ip& host : host_ips_) {
        if (!AllBytes<kIpv4AddrSize>(host.data(), 0x00u)) continue;
        std::copy_n(ip, host.size(), host.begin());
        return static_cast<int32_t>(host_ips_.size());
    }
    return -1;
}

void BroadcomBcm4329ArpAgent::ReplyForHost(const uint8_t* arp) {
    std::vector<uint8_t> frame;
    const bool link_local = arp[kArpOffSenderIp] == kLinkLocal0 && arp[kArpOffSenderIp + 1] == kLinkLocal1;
    if (link_local) {
        frame.insert(frame.end(), agent_mac_.size(), uint8_t{0xFF});
    } else {
        frame.insert(frame.end(), arp + kArpOffSenderMac, arp + kArpOffSenderMac + agent_mac_.size());
    }
    frame.insert(frame.end(), agent_mac_.begin(), agent_mac_.end());
    cerf::be::Append16(frame, kEthTypeArp);
    frame.insert(frame.end(), arp, arp + kArpOffOper);
    cerf::be::Append16(frame, kOpReply);
    frame.insert(frame.end(), agent_mac_.begin(), agent_mac_.end());
    frame.insert(frame.end(), arp + kArpOffTargetIp, arp + kArpOffTargetIp + kIpv4AddrSize);
    frame.insert(frame.end(), arp + kArpOffSenderMac, arp + kArpOffSenderMac + agent_mac_.size());
    frame.insert(frame.end(), arp + kArpOffSenderIp, arp + kArpOffSenderIp + kIpv4AddrSize);
    LOG(Periph, "broadcom bcm4329 arp: replies for host %u.%u.%u.%u\n", arp[kArpOffTargetIp], arp[kArpOffTargetIp + 1],
        arp[kArpOffTargetIp + 2], arp[kArpOffTargetIp + 3]);
    emu_.Get<NetworkBackend>().SendFrame(frame.data(), frame.size());
}

void BroadcomBcm4329ArpAgent::Age() {
    for (Peer& peer : peers_) {
        if (peer.age != 0u) --peer.age;
    }
}

uint32_t BroadcomBcm4329ArpAgent::Word(const std::string& name, const std::vector<uint8_t>& value) const {
    if (value.size() < 4u) Unmodeled(name.c_str(), static_cast<uint32_t>(value.size()));
    return cerf::le::U32(value.data(), 0u);
}

void BroadcomBcm4329ArpAgent::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_arp_mode", mode_);
    w.Write<uint32_t>("bcm4329_arp_enable", enable_);
    w.Write<uint32_t>("bcm4329_arp_peer_age", peer_age_);
    w.WriteBytes("bcm4329_arp_agent_mac", agent_mac_.data(), agent_mac_.size());
    for (const Ip& ip : host_ips_) w.WriteBytes("bcm4329_arp_host_ip", ip.data(), ip.size());
    for (const Peer& peer : peers_) {
        w.WriteBytes("bcm4329_arp_peer_ip", peer.ip.data(), peer.ip.size());
        w.WriteBytes("bcm4329_arp_peer_mac", peer.mac.data(), peer.mac.size());
        w.Write<uint32_t>("bcm4329_arp_peer_age_left", peer.age);
    }
}

void BroadcomBcm4329ArpAgent::RestoreState(StateReader& r) {
    r.Read("bcm4329_arp_mode", mode_);
    r.Read("bcm4329_arp_enable", enable_);
    r.Read("bcm4329_arp_peer_age", peer_age_);
    r.ReadBytes("bcm4329_arp_agent_mac", agent_mac_.data(), agent_mac_.size());
    for (Ip& ip : host_ips_) r.ReadBytes("bcm4329_arp_host_ip", ip.data(), ip.size());
    for (Peer& peer : peers_) {
        r.ReadBytes("bcm4329_arp_peer_ip", peer.ip.data(), peer.ip.size());
        r.ReadBytes("bcm4329_arp_peer_mac", peer.mac.data(), peer.mac.size());
        r.Read("bcm4329_arp_peer_age_left", peer.age);
    }
}

void BroadcomBcm4329ArpAgent::Unmodeled(const char* what, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 arp: %s 0x%08X is not modeled", what, value);
}

REGISTER_SERVICE(BroadcomBcm4329ArpAgent);

}
