#include "broadcom_bcm4329_wl_keys.h"

#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_join.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

using namespace bcm4329_ndis;

namespace {

constexpr uint32_t kOidDot11DefaultKeyId  = 0x0E01018Au;
constexpr uint32_t kOidDot11DefaultKey    = 0x0E01018Bu;
constexpr uint32_t kOidDot11KeyMappingKey = 0x0E01018Cu;

constexpr uint32_t kKeyIdBytes      = 4u;
constexpr uint32_t kMaxKeyId        = 3u;
constexpr uint8_t  kKeyRevision     = 1u;
constexpr uint32_t kKeyObjectSize   = 0x18u;
constexpr uint32_t kKeyIndexOffset  = 4u;
constexpr uint32_t kAlgorithmOffset = 8u;
constexpr uint32_t kMacOffset       = 0x0Cu;
constexpr uint32_t kDeleteOffset    = 0x12u;
constexpr uint32_t kLengthOffset    = 0x14u;
constexpr uint32_t kKeyDataOffset   = 0x16u;
constexpr uint32_t kDeleteFixedBytes = kDeleteOffset + 1u;

constexpr uint32_t kCipherWep40  = 0x001u;
constexpr uint32_t kCipherWep104 = 0x005u;
constexpr uint32_t kCipherWep    = 0x101u;

}

bool BroadcomBcm4329WlKeys::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlKeys::Reset() {
    keys_.fill(DefaultKey{});
    default_key_id_ = 0u;
    primary_        = -1;
}

void BroadcomBcm4329WlKeys::ResetDefaultKeyId() {
    default_key_id_ = 0u;
}

std::optional<BroadcomBcm4329OidReply> BroadcomBcm4329WlKeys::Set(uint32_t oid, const std::vector<uint8_t>& in,
                                                                   uint32_t infra) {
    if (oid == kOidDot11DefaultKeyId) return SetDefaultKeyId(in);
    if (oid == kOidDot11DefaultKey) return SetDefaultKey(in, infra);
    if (oid == kOidDot11KeyMappingKey) Unmodeled("key mapping key set of bytes", static_cast<uint32_t>(in.size()));
    return std::nullopt;
}

BroadcomBcm4329OidReply BroadcomBcm4329WlKeys::SetDefaultKeyId(const std::vector<uint8_t>& in) {
    if (in.size() < kKeyIdBytes) return {kInvalidLength, {}, kKeyIdBytes};
    const uint32_t id = cerf::le::U32(in.data(), 0u);
    if (id > kMaxKeyId) return {kInvalidData, {}, 0u};
    SelectPrimary(id);
    default_key_id_ = id;
    return {};
}

BroadcomBcm4329OidReply BroadcomBcm4329WlKeys::SetDefaultKey(const std::vector<uint8_t>& in, uint32_t infra) {
    const auto bytes = static_cast<uint32_t>(in.size());
    if (bytes < kDeleteFixedBytes) return {kInvalidLength, {}, kDeleteFixedBytes};
    const bool remove = in[kDeleteOffset] != 0u;
    if (!remove) {
        if (bytes < kKeyDataOffset) return {kInvalidLength, {}, kKeyDataOffset};
        const uint32_t needed = cerf::le::U16(in.data(), kLengthOffset) + kKeyDataOffset;
        if (bytes < needed) return {kInvalidLength, {}, needed};
    }
    if (!ObjectHeaderMatches(in, kKeyRevision, kKeyObjectSize)) return {kInvalidData, {}, 0u};
    const uint32_t index = cerf::le::U32(in.data(), kKeyIndexOffset);
    if (index >= kDefaultKeys) Unmodeled("default key index", index);
    const bool primary = index == default_key_id_;
    if (remove) {
        keys_[index] = DefaultKey{};
        if (primary_ == static_cast<int32_t>(index)) primary_ = -1;
        return {};
    }
    DefaultKey key{};
    cerf::inet::MacAddress mac{};
    std::copy_n(in.begin() + kMacOffset, mac.size(), mac.begin());
    const bool mac_given = std::any_of(mac.begin(), mac.end(), [](uint8_t b) { return b != 0u; });
    if (infra != 0u) {
        if (mac_given && mac != emu_.Get<BroadcomBcm4329WlJoin>().CurrentBssid()) return {kInvalidData, {}, 0u};
    } else if (mac_given) {
        key.peer = mac;
    }
    const uint32_t algorithm = cerf::le::U32(in.data(), kAlgorithmOffset);
    if (algorithm != kCipherWep40 && algorithm != kCipherWep104 && algorithm != kCipherWep) {
        Unmodeled("default key algorithm", algorithm);
    }
    key.length = cerf::le::U16(in.data(), kLengthOffset);
    if (key.length > kKeyBytes) Unmodeled("WEP default key length", key.length);
    std::copy_n(in.begin() + kKeyDataOffset, key.length, key.data.begin());
    key.present  = 1u;
    keys_[index] = key;
    if (primary) primary_ = static_cast<int32_t>(index);
    LOG(Periph, "broadcom bcm4329 wl: default key %u of %u bytes installed\n", index, key.length);
    return {};
}

void BroadcomBcm4329WlKeys::SelectPrimary(uint32_t index) {
    if (keys_[index].present != 0u) primary_ = static_cast<int32_t>(index);
}

void BroadcomBcm4329WlKeys::SaveState(StateWriter& w) {
    for (const DefaultKey& key : keys_) {
        w.Write<uint8_t>("bcm4329_key_present", key.present);
        w.Write<uint32_t>("bcm4329_key_length", key.length);
        w.WriteBytes("bcm4329_key_data", key.data.data(), key.data.size());
        w.WriteBytes("bcm4329_key_peer", key.peer.data(), key.peer.size());
    }
    w.Write<uint32_t>("bcm4329_key_default_id", default_key_id_);
    w.Write<int32_t>("bcm4329_key_primary", primary_);
}

void BroadcomBcm4329WlKeys::RestoreState(StateReader& r) {
    for (DefaultKey& key : keys_) {
        r.Read("bcm4329_key_present", key.present);
        r.Read("bcm4329_key_length", key.length);
        r.ReadBytes("bcm4329_key_data", key.data.data(), key.data.size());
        r.ReadBytes("bcm4329_key_peer", key.peer.data(), key.peer.size());
    }
    r.Read("bcm4329_key_default_id", default_key_id_);
    r.Read("bcm4329_key_primary", primary_);
}

void BroadcomBcm4329WlKeys::Unmodeled(const char* what, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 wl: %s 0x%08X is not modeled", what, value);
}

REGISTER_SERVICE(BroadcomBcm4329WlKeys);

}
