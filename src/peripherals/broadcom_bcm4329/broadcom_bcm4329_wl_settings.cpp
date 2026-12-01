#include "broadcom_bcm4329_wl_settings.h"

#include "broadcom_bcm4329_wifi_part_id.h"

#include "../../core/board_parts.h"
#include "../../net/ipv4_packet.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <climits>

namespace cerfcore {

namespace {

constexpr int32_t kBcmeBufTooLong = -15;
constexpr int32_t kBcmeRange      = -29;

constexpr int32_t  kAnyMin    = INT32_MIN;
constexpr int32_t  kAnyMax    = INT32_MAX;

struct CommandSetting {
    uint32_t    get;
    uint32_t    set;
    const char* name;
    int32_t     min;
    int32_t     max;
    bool        boolean;
};

constexpr char kPromisc[]  = "promisc";
constexpr char kAllMulti[] = "allmulti";

constexpr CommandSetting kCommandSettings[] = {
    {9u, 10u, kPromisc, kAnyMin, kAnyMax, true},
    {19u, 20u, "infra", kAnyMin, kAnyMax, false},
    {21u, 22u, "auth", kAnyMin, kAnyMax, false},
    {133u, 134u, "wsec", kAnyMin, kAnyMax, false},
    {164u, 165u, "wpa_auth", kAnyMin, kAnyMax, false},
    {35u, 36u, "plcphdr", kAnyMin, kAnyMax, false},
    {81u, 82u, "wep_restrict", kAnyMin, kAnyMax, false},
    {85u, 86u, "PM", kAnyMin, kAnyMax, false},
    {145u, 146u, "shortslot_override", -1, 1, false},
    {178u, 179u, "protection_control", 0, 2, false},
    {184u, 185u, "scan_channel_time", kAnyMin, kAnyMax, false},
    {186u, 187u, "scan_unassoc_time", kAnyMin, kAnyMax, false},
    {211u, 212u, "interference_mode", kAnyMin, kAnyMax, false},
    {218u, 219u, "fakefrag", kAnyMin, kAnyMax, true},
    {220u, 221u, "pwrout_percentage", kAnyMin, kAnyMax, false},
    {223u, 222u, "bad_frame_preempt", kAnyMin, kAnyMax, false},
};

struct IovarSetting {
    const char* name;
    bool        boolean;
};

constexpr IovarSetting kIovarSettings[] = {
    {"bcn_timeout", false},       {"roam_off", false},     {"txfail_roamthresh", false},
    {"delta_stats_interval", false}, {"assoc_recreate", false}, {"down_override", false},
    {"fragthresh", false},        {"rtsthresh", false},
    {"adv_ps_poll", false},       {"ibss_gmode", false},   {"ibss_nmode", false},
    {"scantime_override", false}, {"media_stream_mode", false}, {"sendup_mgmt", true},
    {kAllMulti, true},
};

struct SettingDefault {
    const char* name;
    int32_t     value;
};

constexpr int32_t kPlcpShort     = 0;
constexpr int32_t kShortslotAuto = -1;
constexpr int32_t kWepRestrictOff = 0;

constexpr SettingDefault kSettingDefaults[] = {
    {"plcphdr", kPlcpShort},
    {"shortslot_override", kShortslotAuto},
    {"wep_restrict", kWepRestrictOff},
};

constexpr uint32_t kWlcSetRoamTrigger  = 55u;
constexpr int32_t  kRoamTriggerMin     = -100;
constexpr int32_t  kRoamTriggerMax     = 2;
constexpr uint32_t kRoamTriggerBytes   = 8u;
constexpr uint32_t kWlcSetCountry      = 84u;
constexpr uint32_t kCountryAbbrevMax   = 3u;
constexpr char     kJoinPref[]         = "join_pref";
constexpr char     kMulticastList[]    = "mcast_list";
constexpr uint32_t kMaxMulticast       = 32u;

const IovarSetting* FindIovar(const std::string& name) {
    for (const IovarSetting& s : kIovarSettings) {
        if (name == s.name) return &s;
    }
    return nullptr;
}

}

bool BroadcomBcm4329WlSettings::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlSettings::Reset() {
    values_.clear();
    for (const SettingDefault& d : kSettingDefaults) values_[d.name] = d.value;
    join_pref_.clear();
    country_.clear();
    multicast_list_.clear();
}

std::optional<BroadcomBcm4329WlReply> BroadcomBcm4329WlSettings::Command(
    uint32_t cmd, const std::vector<uint8_t>& value) {
    if (cmd == kWlcSetRoamTrigger) return SetRoamTrigger(value);
    if (cmd == kWlcSetCountry) return SetCountry(value);
    for (const CommandSetting& s : kCommandSettings) {
        if (cmd == s.set) {
            const int32_t v = Word(value, 0u, cmd);
            return Store(s.name, s.boolean ? (v != 0 ? 1 : 0) : v, s.min, s.max);
        }
        if (cmd == s.get) return Stored(s.name, cmd);
    }
    return std::nullopt;
}

std::optional<BroadcomBcm4329WlReply> BroadcomBcm4329WlSettings::GetIovar(const std::string& name) const {
    if (name == kJoinPref) {
        if (join_pref_.empty()) Unmodeled("get of unset iovar", name, 0u);
        return BroadcomBcm4329WlReply{0, join_pref_};
    }
    if (name == kMulticastList) {
        if (multicast_list_.empty()) Unmodeled("get of unset iovar", name, 0u);
        return BroadcomBcm4329WlReply{0, multicast_list_};
    }
    if (!FindIovar(name)) return std::nullopt;
    return Stored(name, 0u);
}

std::optional<BroadcomBcm4329WlReply> BroadcomBcm4329WlSettings::SetIovar(
    const std::string& name, const std::vector<uint8_t>& value) {
    if (name == kJoinPref) {
        if (value.empty()) Unmodeled("empty join_pref", name, 0u);
        join_pref_ = value;
        return BroadcomBcm4329WlReply{0, {}};
    }
    if (name == kMulticastList) return SetMulticastList(value);
    const IovarSetting* s = FindIovar(name);
    if (!s) return std::nullopt;
    const int32_t v = Word(value, 0u, 0u);
    return Store(name, s->boolean ? (v != 0 ? 1 : 0) : v, kAnyMin, kAnyMax);
}

BroadcomBcm4329WlReply BroadcomBcm4329WlSettings::Stored(const std::string& name, uint32_t cmd) const {
    const auto it = values_.find(name);
    if (it == values_.end()) Unmodeled("get of unset setting", name, cmd);
    return {0, cerf::le::Bytes32(static_cast<uint32_t>(it->second))};
}

uint32_t BroadcomBcm4329WlSettings::GetWord(uint32_t cmd) {
    return cerf::le::U32(Command(cmd, {})->data.data(), 0u);
}

void BroadcomBcm4329WlSettings::SetWord(uint32_t cmd, uint32_t value) {
    Command(cmd, cerf::le::Bytes32(value));
}

bool BroadcomBcm4329WlSettings::Promiscuous() const {
    return ValueOrZero(kPromisc) != 0;
}

bool BroadcomBcm4329WlSettings::MulticastAccepted(const uint8_t* address) const {
    if (ValueOrZero(kAllMulti) != 0) return true;
    if (multicast_list_.empty()) return false;
    const uint32_t count = cerf::le::U32(multicast_list_.data(), 0u);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* entry = multicast_list_.data() + 4u + i * cerf::inet::kEthMacSize;
        if (std::equal(entry, entry + cerf::inet::kEthMacSize, address)) return true;
    }
    return false;
}

int32_t BroadcomBcm4329WlSettings::ValueOrZero(const char* name) const {
    const auto it = values_.find(name);
    return it == values_.end() ? 0 : it->second;
}

BroadcomBcm4329WlReply BroadcomBcm4329WlSettings::Store(const std::string& name, int32_t value,
                                                        int32_t min, int32_t max) {
    if (value < min || value > max) return {kBcmeRange, {}};
    values_[name] = value;
    LOG(Periph, "broadcom bcm4329 wl: %s = %d\n", name.c_str(), value);
    return {0, {}};
}

BroadcomBcm4329WlReply BroadcomBcm4329WlSettings::SetRoamTrigger(const std::vector<uint8_t>& value) {
    if (value.size() < kRoamTriggerBytes) {
        Unmodeled("roam trigger length", "roam_trigger", static_cast<uint32_t>(value.size()));
    }
    const int32_t trigger = Word(value, 0u, kWlcSetRoamTrigger);
    if (trigger < kRoamTriggerMin || trigger > kRoamTriggerMax) return {kBcmeRange, {}};
    if (trigger >= 0) Unmodeled("roam trigger relative to the band default", "roam_trigger",
                                static_cast<uint32_t>(trigger));
    return Store("roam_trigger", trigger, kAnyMin, kAnyMax);
}

BroadcomBcm4329WlReply BroadcomBcm4329WlSettings::SetCountry(const std::vector<uint8_t>& value) {
    const auto end = std::find(value.begin(), value.end(), uint8_t{0});
    if (static_cast<uint32_t>(end - value.begin()) > kCountryAbbrevMax) return {kBcmeBufTooLong, {}};
    country_.assign(value.begin(), end);
    LOG(Periph, "broadcom bcm4329 wl: country %s\n", country_.c_str());
    return {0, {}};
}

BroadcomBcm4329WlReply BroadcomBcm4329WlSettings::SetMulticastList(const std::vector<uint8_t>& value) {
    const uint32_t count = static_cast<uint32_t>(Word(value, 0u, 0u));
    if (count > kMaxMulticast || value.size() < 4u + count * cerf::inet::kEthMacSize) {
        Unmodeled("multicast list", kMulticastList, count);
    }
    multicast_list_.assign(value.begin(), value.begin() + 4u + count * cerf::inet::kEthMacSize);
    LOG(Periph, "broadcom bcm4329 wl: multicast list of %u addresses\n", count);
    return {0, {}};
}

int32_t BroadcomBcm4329WlSettings::Word(const std::vector<uint8_t>& value, uint32_t index,
                                        uint32_t cmd) const {
    if (value.size() < (index + 1u) * 4u) {
        Unmodeled("value shorter than its word", "command", cmd);
    }
    return static_cast<int32_t>(cerf::le::U32(value.data(), index * 4u));
}

void BroadcomBcm4329WlSettings::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_wl_values", static_cast<uint32_t>(values_.size()));
    for (const auto& [name, value] : values_) {
        w.Write<uint32_t>("bcm4329_wl_value_name_bytes", static_cast<uint32_t>(name.size()));
        w.WriteBytes("bcm4329_wl_value_name", name.data(), name.size());
        w.Write<int32_t>("bcm4329_wl_value", value);
    }
    w.Write<uint32_t>("bcm4329_wl_join_pref_bytes", static_cast<uint32_t>(join_pref_.size()));
    w.WriteBytes("bcm4329_wl_join_pref", join_pref_.data(), join_pref_.size());
    w.Write<uint32_t>("bcm4329_wl_country_bytes", static_cast<uint32_t>(country_.size()));
    w.WriteBytes("bcm4329_wl_country", country_.data(), country_.size());
    w.Write<uint32_t>("bcm4329_wl_mcast_list_bytes", static_cast<uint32_t>(multicast_list_.size()));
    w.WriteBytes("bcm4329_wl_mcast_list", multicast_list_.data(), multicast_list_.size());
}

void BroadcomBcm4329WlSettings::RestoreState(StateReader& r) {
    uint32_t count = 0u;
    r.Read("bcm4329_wl_values", count);
    values_.clear();
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t bytes = 0u;
        r.Read("bcm4329_wl_value_name_bytes", bytes);
        std::string name(bytes, '\0');
        r.ReadBytes("bcm4329_wl_value_name", name.data(), name.size());
        int32_t value = 0;
        r.Read("bcm4329_wl_value", value);
        values_[name] = value;
    }
    uint32_t join_bytes = 0u;
    r.Read("bcm4329_wl_join_pref_bytes", join_bytes);
    join_pref_.resize(join_bytes);
    r.ReadBytes("bcm4329_wl_join_pref", join_pref_.data(), join_pref_.size());
    uint32_t country_bytes = 0u;
    r.Read("bcm4329_wl_country_bytes", country_bytes);
    country_.resize(country_bytes);
    r.ReadBytes("bcm4329_wl_country", country_.data(), country_.size());
    uint32_t mcast_bytes = 0u;
    r.Read("bcm4329_wl_mcast_list_bytes", mcast_bytes);
    multicast_list_.resize(mcast_bytes);
    r.ReadBytes("bcm4329_wl_mcast_list", multicast_list_.data(), multicast_list_.size());
}

void BroadcomBcm4329WlSettings::Unmodeled(const char* what, const std::string& name, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 wl: %s %s 0x%08X is not modeled", what, name.c_str(), value);
}

REGISTER_SERVICE(BroadcomBcm4329WlSettings);

}
