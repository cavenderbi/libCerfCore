#include "broadcom_bcm4329_wl_join.h"

#include "broadcom_bcm4329_radio.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_commands.h"
#include "broadcom_bcm4329_wl_events.h"
#include "broadcom_bcm4329_wl_scan.h"

#include "../../core/board_parts.h"
#include "../../net/virtual_access_point.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <cstring>

namespace cerfcore {

namespace {

constexpr uint32_t kNdisInvalidState      = 0xC0000184u;
constexpr uint32_t kNdisPowerStateInvalid = 0xC0232002u;

constexpr uint32_t kInfrastructure = 1u;
constexpr uint32_t kSsidMax        = 32u;

constexpr uint32_t kEventBssTypeInfrastructure = 0u;
constexpr uint32_t kAuthAlgorithmOpen          = 0u;
constexpr uint32_t kStatusCodeAuthMismatch     = 13u;
constexpr uint32_t kReasonDisassocLeaving      = 8u;

constexpr uint32_t kWlcGetAuth    = 21u;
constexpr uint32_t kWlcGetWsec    = 133u;
constexpr uint32_t kWlcGetWpaAuth = 164u;

constexpr uint32_t kMacModeDeny  = 1u;
constexpr uint32_t kMacModeAllow = 2u;

constexpr uint16_t kCapabilityPrivacy = 0x0010u;

constexpr char     kAssocInfo[]         = "assoc_info";
constexpr char     kAssocReqIes[]       = "assoc_req_ies";
constexpr char     kAssocRespIes[]      = "assoc_resp_ies";
constexpr uint32_t kAssocReqFixedBytes  = 4u;
constexpr uint32_t kAssocRespFixedBytes = 6u;
constexpr uint32_t kAssocFlagsNone      = 0u;
constexpr uint16_t kListenIntervalStub  = 10u;
constexpr uint16_t kStatusSuccess       = 0u;

}

bool BroadcomBcm4329WlJoin::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlJoin::Reset() {
    mac_mode_ = 0u;
    mac_list_.clear();
    connect_pending_ = false;
    associated_      = false;
    bssid_.fill(0u);
    beacon_timestamp_ = 0u;
}

void BroadcomBcm4329WlJoin::SetMacFilter(uint32_t mode, std::vector<MacAddress> list) {
    mac_mode_ = mode;
    mac_list_ = std::move(list);
    LOG(Periph, "broadcom bcm4329 wl: mac filter mode %u with %u addresses\n", mac_mode_,
        static_cast<unsigned>(mac_list_.size()));
}

BroadcomBcm4329OidReply BroadcomBcm4329WlJoin::Connect(uint32_t infra, const std::vector<uint8_t>& ssid) {
    if (connect_pending_) return {kNdisInvalidState, {}, 0u};
    auto& radio = emu_.Get<BroadcomBcm4329Radio>();
    radio.Hold();
    if (!radio.IsUp()) {
        radio.Release();
        return {kNdisPowerStateInvalid, {}, 0u};
    }
    connect_pending_ = true;
    if (infra != kInfrastructure) Unmodeled("join of bss type", infra);
    if (ssid.size() > kSsidMax) Unmodeled("join of SSID length", static_cast<uint32_t>(ssid.size()));
    Join(ssid);
    radio.Release();
    return {};
}

BroadcomBcm4329OidReply BroadcomBcm4329WlJoin::Disconnect() {
    if (!connect_pending_ || !associated_) return {kNdisInvalidState, {}, 0u};
    SoftReset();
    return {};
}

void BroadcomBcm4329WlJoin::SoftReset() {
    emu_.Get<BroadcomBcm4329WlScan>().Abort();
    if (associated_) Disassociate();
}

void BroadcomBcm4329WlJoin::Disassociate() {
    using Events = BroadcomBcm4329WlEvents;
    auto& events = emu_.Get<Events>();
    associated_ = false;
    events.Post({.type = Events::kDisassoc, .reason = kReasonDisassocLeaving, .addr = bssid_});
    events.Post({.type = Events::kNdisLink, .addr = bssid_});
    emu_.Get<BroadcomBcm4329Radio>().SetAssociated(false);
    LOG(Periph, "broadcom bcm4329 wl: disassociated from %02X:%02X:%02X:%02X:%02X:%02X\n", bssid_[0], bssid_[1],
        bssid_[2], bssid_[3], bssid_[4], bssid_[5]);
}

void BroadcomBcm4329WlJoin::EndConnect() {
    SoftReset();
    connect_pending_ = false;
}

bool BroadcomBcm4329WlJoin::Associated() const {
    return associated_;
}

BroadcomBcm4329WlJoin::MacAddress BroadcomBcm4329WlJoin::CurrentBssid() const {
    return associated_ ? bssid_ : MacAddress{};
}

uint64_t BroadcomBcm4329WlJoin::BeaconTimestamp() const {
    return beacon_timestamp_;
}

std::optional<BroadcomBcm4329WlReply> BroadcomBcm4329WlJoin::GetIovar(const std::string& name, uint32_t out_len) const {
    std::vector<uint8_t> data;
    if (name == kAssocInfo) {
        data = AssocInfo();
    } else if (name == kAssocReqIes) {
        data = RequestElements();
    } else if (name == kAssocRespIes) {
        data = emu_.Get<VirtualAccessPoint>().AssociationResponseElements();
    } else {
        return std::nullopt;
    }
    if (out_len < data.size()) Unmodeled("association iovar buffer", out_len);
    return BroadcomBcm4329WlReply{0, std::move(data)};
}

std::vector<uint8_t> BroadcomBcm4329WlJoin::RequestElements() const {
    const auto& ap = emu_.Get<VirtualAccessPoint>();
    const std::vector<uint8_t> rates = emu_.Get<BroadcomBcm4329WlCommands>().CurrentRates();
    std::vector<uint8_t> out = ap.SsidElement(ap.Ssid());
    const std::vector<uint8_t> supported = ap.SupportedRatesElement(rates);
    out.insert(out.end(), supported.begin(), supported.end());
    const std::vector<uint8_t> extended = ap.ExtendedRatesElement(rates);
    out.insert(out.end(), extended.begin(), extended.end());
    return out;
}

std::vector<uint8_t> BroadcomBcm4329WlJoin::AssocInfo() const {
    const auto& ap = emu_.Get<VirtualAccessPoint>();
    std::vector<uint8_t> out;
    cerf::le::Append32(out, static_cast<uint32_t>(kAssocReqFixedBytes + RequestElements().size()));
    cerf::le::Append32(out, static_cast<uint32_t>(kAssocRespFixedBytes + ap.AssociationResponseElements().size()));
    cerf::le::Append32(out, kAssocFlagsNone);
    cerf::le::Append16(out, ap.Capability());
    cerf::le::Append16(out, kListenIntervalStub);
    out.insert(out.end(), cerf::inet::kEthMacSize, uint8_t{0});
    cerf::le::Append16(out, ap.Capability());
    cerf::le::Append16(out, kStatusSuccess);
    cerf::le::Append16(out, ap.AssociationId());
    return out;
}

void BroadcomBcm4329WlJoin::Join(const std::vector<uint8_t>& ssid) {
    using Events = BroadcomBcm4329WlEvents;
    auto& events = emu_.Get<Events>();
    auto& radio  = emu_.Get<BroadcomBcm4329Radio>();
    emu_.Get<BroadcomBcm4329WlScan>().Abort();
    events.Post({.type = Events::kJoinStart, .auth_type = kEventBssTypeInfrastructure});
    radio.Hold();
    if (!AccessPointMatches(ssid)) {
        events.Post({.type = Events::kSetSsid, .status = Events::kStatusNoNetworks});
        radio.Release();
        events.Post({.type = Events::kScanComplete});
        LOG(Periph, "broadcom bcm4329 wl: join finds no network\n");
        return;
    }
    const MacAddress bssid = emu_.Get<VirtualAccessPoint>().Bssid();
    beacon_timestamp_ = emu_.Get<VirtualAccessPoint>().TimestampUs();
    events.Post({.type = Events::kAssocStart, .addr = bssid});
    radio.Release();
    events.Post({.type = Events::kScanComplete});
    const uint32_t auth = emu_.Get<BroadcomBcm4329WlSettings>().GetWord(kWlcGetAuth);
    if (auth != kAuthAlgorithmOpen) {
        events.Post({.type = Events::kAuth, .status = Events::kStatusFail, .reason = kStatusCodeAuthMismatch,
                     .auth_type = auth, .addr = bssid});
        events.Post({.type = Events::kSetSsid, .status = Events::kStatusFail});
        LOG(Periph, "broadcom bcm4329 wl: the open network refuses authentication algorithm %u\n", auth);
        return;
    }
    events.Post({.type = Events::kAuth, .auth_type = kAuthAlgorithmOpen, .addr = bssid});
    events.Post({.type = Events::kAssoc, .addr = bssid});
    associated_ = true;
    bssid_      = bssid;
    radio.SetAssociated(true);
    events.Post({.type = Events::kNdisLink, .flags = Events::kFlagLink, .addr = bssid});
    events.Post({.type = Events::kSetSsid, .addr = bssid});
    LOG(Periph, "broadcom bcm4329 wl: associated with %02X:%02X:%02X:%02X:%02X:%02X\n", bssid[0], bssid[1], bssid[2],
        bssid[3], bssid[4], bssid[5]);
}

bool BroadcomBcm4329WlJoin::AccessPointMatches(const std::vector<uint8_t>& ssid) const {
    const auto& ap = emu_.Get<VirtualAccessPoint>();
    const std::string name = ap.Ssid();
    if (ssid.size() != name.size() || std::memcmp(ssid.data(), name.data(), ssid.size()) != 0) return false;
    return MacAllowed(ap.Bssid()) && EncryptionMatches();
}

bool BroadcomBcm4329WlJoin::EncryptionMatches() const {
    auto& settings = emu_.Get<BroadcomBcm4329WlSettings>();
    const bool station_encrypts =
        settings.GetWord(kWlcGetWsec) != 0u || settings.GetWord(kWlcGetWpaAuth) != 0u;
    const bool bss_private = (emu_.Get<VirtualAccessPoint>().Capability() & kCapabilityPrivacy) != 0u;
    return station_encrypts == bss_private;
}

bool BroadcomBcm4329WlJoin::MacAllowed(const MacAddress& bssid) const {
    const bool listed = std::find(mac_list_.begin(), mac_list_.end(), bssid) != mac_list_.end();
    if (mac_mode_ == kMacModeDeny) return !listed;
    if (mac_mode_ == kMacModeAllow) return listed;
    return true;
}

void BroadcomBcm4329WlJoin::Unmodeled(const char* what, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 wl: %s 0x%08X is not modeled", what, value);
}

void BroadcomBcm4329WlJoin::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_join_mac_mode", mac_mode_);
    w.Write<uint32_t>("bcm4329_join_mac_count", static_cast<uint32_t>(mac_list_.size()));
    for (const MacAddress& mac : mac_list_) w.WriteBytes("bcm4329_join_mac", mac.data(), mac.size());
    w.Write<uint8_t>("bcm4329_join_connect_pending", connect_pending_ ? 1u : 0u);
    w.Write<uint8_t>("bcm4329_join_associated", associated_ ? 1u : 0u);
    w.WriteBytes("bcm4329_join_bssid", bssid_.data(), bssid_.size());
    w.Write<uint64_t>("bcm4329_join_beacon_timestamp", beacon_timestamp_);
}

void BroadcomBcm4329WlJoin::RestoreState(StateReader& r) {
    r.Read("bcm4329_join_mac_mode", mac_mode_);
    uint32_t count = 0u;
    r.Read("bcm4329_join_mac_count", count);
    mac_list_.assign(count, MacAddress{});
    for (MacAddress& mac : mac_list_) r.ReadBytes("bcm4329_join_mac", mac.data(), mac.size());
    uint8_t pending = 0u;
    r.Read("bcm4329_join_connect_pending", pending);
    connect_pending_ = pending != 0u;
    uint8_t associated = 0u;
    r.Read("bcm4329_join_associated", associated);
    associated_ = associated != 0u;
    r.ReadBytes("bcm4329_join_bssid", bssid_.data(), bssid_.size());
    r.Read("bcm4329_join_beacon_timestamp", beacon_timestamp_);
}

REGISTER_SERVICE(BroadcomBcm4329WlJoin);

}
