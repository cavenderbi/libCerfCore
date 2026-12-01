#include "broadcom_bcm4329_wl_security.h"

#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_settings.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <iterator>

namespace cerfcore {

namespace {

constexpr uint32_t kOidDot11EnabledAuthAlgorithm   = 0x0E010185u;
constexpr uint32_t kOidDot11EnabledUnicastCipher   = 0x0E010187u;
constexpr uint32_t kOidDot11EnabledMulticastCipher = 0x0E010189u;
constexpr uint32_t kOidDot11ExcludeUnencrypted     = 0x0E010182u;
constexpr uint32_t kWlcSetWepRestrict              = 82u;
constexpr uint32_t kOidDot11PrivacyExemptionList   = 0x0E010184u;
constexpr uint32_t kExemptionMinBytes              = 8u;
constexpr uint32_t kExemptionListBytes             = 0x14u;
constexpr uint32_t kExemptionEntriesOffset         = 4u;
constexpr uint32_t kExemptionEntryOffset           = 12u;
constexpr uint32_t kExemptionEntryEnd              = 18u;

constexpr uint8_t  kListRevision          = 1u;
constexpr uint32_t kAuthListBytes         = 0x10u;
constexpr uint32_t kAuthListEntriesOffset = 4u;
constexpr uint32_t kAuthListFirstOffset   = 12u;

constexpr uint32_t kAuthAlgoOpen      = 1u;
constexpr uint32_t kAuthAlgoSharedKey = 2u;
constexpr uint32_t kAuthAlgoRsna      = 6u;
constexpr uint32_t kAuthAlgoRsnaPsk   = 7u;

constexpr uint32_t kWlcSetAuth    = 22u;
constexpr uint32_t kWlcGetWsec    = 133u;
constexpr uint32_t kWlcSetWsec    = 134u;
constexpr uint32_t kWlcSetWpaAuth = 165u;

constexpr uint32_t kAuthOpen            = 0u;
constexpr uint32_t kAuthShared          = 1u;
constexpr uint32_t kWpaAuthDisabled     = 0u;
constexpr uint32_t kWpa2AuthUnspecified = 0x40u;
constexpr uint32_t kWpa2AuthPsk         = 0x80u;

constexpr uint32_t kWsecWep        = 1u;
constexpr uint32_t kWsecAes        = 4u;
constexpr uint32_t kWsecWepTkipAes = 7u;
constexpr uint32_t kWsecWepBit     = 0x1u;
constexpr uint32_t kWsecTkipBit    = 0x2u;
constexpr uint32_t kWsecAesBit     = 0x4u;
constexpr uint32_t kWsecSms4Bit    = 0x100u;

constexpr uint32_t kNdisNotAccepted = 0x00010003u;

constexpr uint32_t kGroupCipherNone = 0x01u;
constexpr uint32_t kGroupCipherWep  = 0x02u;
constexpr uint32_t kGroupCipherTkip = 0x10u;
constexpr uint32_t kGroupCipherCcmp = 0x20u;
constexpr uint32_t kGroupCipherIhv  = 0x40u;
constexpr uint8_t  kWepCipherWep    = 0x1u;
constexpr uint8_t  kWepCipherWep40  = 0x2u;
constexpr uint8_t  kWepCipherWep104 = 0x4u;

constexpr uint32_t kCipherNone    = 0x0u;
constexpr uint32_t kCipherWep40   = 0x1u;
constexpr uint32_t kCipherTkip    = 0x2u;
constexpr uint32_t kCipherCcmp    = 0x4u;
constexpr uint32_t kCipherWep104  = 0x5u;
constexpr uint32_t kCipherWep     = 0x101u;
constexpr uint32_t kCipherIhvSms4 = 0x80000010u;

struct WpaAuthMapping {
    uint32_t algorithm;
    uint32_t wpa_auth;
};

constexpr WpaAuthMapping kWpaAuthMappings[] = {
    {3u, 0x2u}, {4u, 0x4u}, {kAuthAlgoRsna, kWpa2AuthUnspecified}, {kAuthAlgoRsnaPsk, kWpa2AuthPsk},
    {0x80000010u, 0x400u}, {0x80000011u, 0x800u},
};

}

bool BroadcomBcm4329WlSecurity::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlSecurity::Reset() {
    exemption_.fill(0u);
}

void BroadcomBcm4329WlSecurity::Defaults(uint32_t infra) {
    const uint32_t wpa_auth = infra != 0u ? kWpa2AuthUnspecified : kWpa2AuthPsk;
    auto& settings = emu_.Get<BroadcomBcm4329WlSettings>();
    settings.SetWord(kWlcSetAuth, kAuthOpen);
    settings.SetWord(kWlcSetWpaAuth, wpa_auth);
    auth_algorithm_ = infra != 0u ? kAuthAlgoRsna : kAuthAlgoRsnaPsk;
    Ciphers(wpa_auth, infra);
}

std::optional<BroadcomBcm4329OidReply> BroadcomBcm4329WlSecurity::Query(uint32_t oid, uint32_t out_len) const {
    if (oid == kOidDot11EnabledAuthAlgorithm) {
        return bcm4329_ndis::Written(bcm4329_ndis::AlgorithmList({auth_algorithm_}), out_len);
    }
    if (oid == kOidDot11EnabledUnicastCipher) {
        return bcm4329_ndis::Written(bcm4329_ndis::AlgorithmList({UnicastCipher()}), out_len);
    }
    if (oid == kOidDot11EnabledMulticastCipher) {
        return bcm4329_ndis::Written(bcm4329_ndis::AlgorithmList(MulticastCiphers()), out_len);
    }
    return std::nullopt;
}

std::optional<BroadcomBcm4329OidReply> BroadcomBcm4329WlSecurity::Set(uint32_t oid, const std::vector<uint8_t>& in,
                                                                     uint32_t infra) {
    if (oid == kOidDot11EnabledAuthAlgorithm) return SetAuthAlgorithm(in, infra);
    if (oid == kOidDot11EnabledUnicastCipher) return SetUnicastCipher(in, infra);
    if (oid == kOidDot11EnabledMulticastCipher) return SetMulticastCiphers(in);
    if (oid == kOidDot11ExcludeUnencrypted) {
        if (in.empty()) return BroadcomBcm4329OidReply{bcm4329_ndis::kInvalidLength, {}, 1u};
        emu_.Get<BroadcomBcm4329WlSettings>().SetWord(kWlcSetWepRestrict, in[0]);
        return BroadcomBcm4329OidReply{};
    }
    if (oid == kOidDot11PrivacyExemptionList) return SetPrivacyExemption(in);
    return std::nullopt;
}

BroadcomBcm4329OidReply BroadcomBcm4329WlSecurity::SetPrivacyExemption(const std::vector<uint8_t>& in) {
    using namespace bcm4329_ndis;
    if (in.size() < kExemptionMinBytes) return {kInvalidLength, {}, kExemptionMinBytes};
    if (!ObjectHeaderMatches(in, kListRevision, kExemptionListBytes)) return {kInvalidData, {}, 0u};
    const uint32_t entries = cerf::le::U32(in.data(), kExemptionEntriesOffset);
    if (entries == 0u) {
        exemption_.fill(0u);
        return {};
    }
    if (entries > 1u) return {kInvalidLength, {}, kExemptionListBytes};
    if (in.size() < kExemptionEntryEnd) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 wl: privacy exemption entry in %u bytes is not modeled",
                              static_cast<unsigned>(in.size()));
    }
    for (size_t i = 0; i < exemption_.size(); ++i) {
        exemption_[i] = cerf::le::U16(in.data(), kExemptionEntryOffset + i * 2u);
    }
    LOG(Periph, "broadcom bcm4329 wl: dot11 privacy exemption ether type 0x%04X action %u packet type %u\n",
        exemption_[0], exemption_[1], exemption_[2]);
    return {};
}

std::optional<BroadcomBcm4329OidReply> BroadcomBcm4329WlSecurity::CheckList(const std::vector<uint8_t>& in) const {
    using namespace bcm4329_ndis;
    if (in.size() < kListHeaderBytes) return BroadcomBcm4329OidReply{kInvalidLength, {}, kAuthListBytes};
    const uint32_t entries = cerf::le::U32(in.data(), kAuthListEntriesOffset);
    if (entries == 0u) return BroadcomBcm4329OidReply{kInvalidData, {}, 0u};
    const uint64_t needed = uint64_t{entries} * 4u + kListHeaderBytes;
    if (in.size() < needed) return BroadcomBcm4329OidReply{kInvalidLength, {}, static_cast<uint32_t>(needed)};
    if (!ObjectHeaderMatches(in, kListRevision, kAuthListBytes)) return BroadcomBcm4329OidReply{kInvalidData, {}, 0u};
    return std::nullopt;
}

BroadcomBcm4329OidReply BroadcomBcm4329WlSecurity::SetUnicastCipher(const std::vector<uint8_t>& in, uint32_t infra) {
    if (auto failure = CheckList(in)) return *failure;
    const uint32_t cipher = cerf::le::U32(in.data(), kAuthListFirstOffset);
    if (infra == 0u && auth_algorithm_ == kAuthAlgoRsnaPsk && cipher != kCipherCcmp) {
        return {bcm4329_ndis::kInvalidData, {}, 0u};
    }
    const bool wep_only = auth_algorithm_ == kAuthAlgoOpen || (infra == 1u && auth_algorithm_ == kAuthAlgoSharedKey);
    if (wep_only && cipher != kCipherNone && cipher != kCipherWep && cipher != kCipherWep40 &&
        cipher != kCipherWep104) {
        return {bcm4329_ndis::kInvalidData, {}, 0u};
    }
    auto& settings = emu_.Get<BroadcomBcm4329WlSettings>();
    uint32_t wsec = settings.GetWord(kWlcGetWsec);
    switch (cipher) {
    case kCipherNone:
        wsec = 0u;
        wep_ciphers_ = 0u;
        break;
    case kCipherWep:
    case kCipherWep40:
    case kCipherWep104:
        wsec = (wsec & ~(kWsecTkipBit | kWsecAesBit)) | kWsecWepBit;
        wep_ciphers_ |= WepCipherBit(cipher);
        break;
    case kCipherTkip:
        wsec = (wsec & ~kWsecAesBit) | kWsecTkipBit;
        break;
    case kCipherCcmp:
        wsec |= kWsecAesBit;
        break;
    case kCipherIhvSms4:
        wsec = kWsecSms4Bit;
        break;
    default:
        return {kNdisNotAccepted, {}, 0u};
    }
    settings.SetWord(kWlcSetWsec, wsec);
    LOG(Periph, "broadcom bcm4329 wl: dot11 unicast cipher 0x%08X, wsec 0x%X\n", cipher, wsec);
    return {};
}

BroadcomBcm4329OidReply BroadcomBcm4329WlSecurity::SetMulticastCiphers(const std::vector<uint8_t>& in) {
    if (auto failure = CheckList(in)) return *failure;
    const uint32_t entries = cerf::le::U32(in.data(), kAuthListEntriesOffset);
    wep_ciphers_ = 0u;
    group_ciphers_ = 0u;
    uint32_t wsec = 0u;
    for (uint32_t i = 0; i < entries; ++i) {
        const uint32_t cipher = cerf::le::U32(in.data(), kAuthListFirstOffset + i * 4u);
        switch (cipher) {
        case kCipherNone:
            group_ciphers_ |= kGroupCipherNone;
            break;
        case kCipherWep:
        case kCipherWep40:
        case kCipherWep104:
            wsec |= kWsecWepBit;
            group_ciphers_ |= kGroupCipherWep;
            wep_ciphers_ |= WepCipherBit(cipher);
            break;
        case kCipherTkip:
            wsec |= kWsecTkipBit;
            group_ciphers_ |= kGroupCipherTkip;
            break;
        case kCipherCcmp:
            wsec |= kWsecAesBit;
            group_ciphers_ |= kGroupCipherCcmp;
            break;
        case kCipherIhvSms4:
            wsec |= kWsecSms4Bit;
            group_ciphers_ |= kGroupCipherIhv;
            break;
        default:
            return {kNdisNotAccepted, {}, 0u};
        }
    }
    emu_.Get<BroadcomBcm4329WlSettings>().SetWord(kWlcSetWsec, wsec);
    LOG(Periph, "broadcom bcm4329 wl: dot11 multicast ciphers 0x%X, wsec 0x%X\n", group_ciphers_, wsec);
    return {};
}

uint8_t BroadcomBcm4329WlSecurity::WepCipherBit(uint32_t cipher) {
    if (cipher == kCipherWep) return kWepCipherWep;
    if (cipher == kCipherWep40) return kWepCipherWep40;
    return kWepCipherWep104;
}

BroadcomBcm4329OidReply BroadcomBcm4329WlSecurity::SetAuthAlgorithm(const std::vector<uint8_t>& in, uint32_t infra) {
    using namespace bcm4329_ndis;
    if (auto failure = CheckList(in)) return *failure;
    const uint32_t algorithm = cerf::le::U32(in.data(), kAuthListFirstOffset);
    uint32_t auth = kAuthOpen;
    uint32_t wpa_auth = kWpaAuthDisabled;
    if (algorithm == kAuthAlgoSharedKey && infra != 0u) {
        auth = kAuthShared;
    } else if (algorithm != kAuthAlgoOpen) {
        if (infra == 0u && algorithm != kAuthAlgoRsnaPsk) return {kInvalidData, {}, 0u};
        const auto mapping = std::find_if(std::begin(kWpaAuthMappings), std::end(kWpaAuthMappings),
                                          [algorithm](const WpaAuthMapping& m) { return m.algorithm == algorithm; });
        if (mapping == std::end(kWpaAuthMappings)) {
            Ciphers(kWpaAuthDisabled, infra);
            return {kInvalidData, {}, 0u};
        }
        wpa_auth = mapping->wpa_auth;
    }
    auto& settings = emu_.Get<BroadcomBcm4329WlSettings>();
    settings.SetWord(kWlcSetAuth, auth);
    settings.SetWord(kWlcSetWpaAuth, wpa_auth);
    auth_algorithm_ = algorithm;
    Ciphers(wpa_auth, infra);
    LOG(Periph, "broadcom bcm4329 wl: dot11 auth algorithm 0x%08X\n", algorithm);
    return {};
}

void BroadcomBcm4329WlSecurity::Ciphers(uint32_t wpa_auth, uint32_t infra) {
    auto& settings = emu_.Get<BroadcomBcm4329WlSettings>();
    if (wpa_auth == kWpaAuthDisabled) {
        group_ciphers_ = kGroupCipherNone | kGroupCipherWep;
        settings.SetWord(kWlcSetWsec, kWsecWep);
        wep_ciphers_ = kWepCipherWep;
        return;
    }
    if (infra == 0u) {
        group_ciphers_ = kGroupCipherCcmp;
        settings.SetWord(kWlcSetWsec, kWsecAes);
    } else {
        group_ciphers_ = kGroupCipherCcmp | kGroupCipherTkip | kGroupCipherWep;
        settings.SetWord(kWlcSetWsec, kWsecWepTkipAes);
    }
    wep_ciphers_ = kWepCipherWep40 | kWepCipherWep104;
}

uint32_t BroadcomBcm4329WlSecurity::UnicastCipher() const {
    const uint32_t wsec = emu_.Get<BroadcomBcm4329WlSettings>().GetWord(kWlcGetWsec);
    if (wsec & kWsecAesBit) return kCipherCcmp;
    if (wsec & kWsecTkipBit) return kCipherTkip;
    if (wsec & kWsecWepBit) return kCipherWep;
    if (wsec & kWsecSms4Bit) return kCipherIhvSms4;
    return kCipherNone;
}

std::vector<uint32_t> BroadcomBcm4329WlSecurity::MulticastCiphers() const {
    std::vector<uint32_t> out;
    if (group_ciphers_ & kGroupCipherIhv) out.push_back(kCipherIhvSms4);
    if (group_ciphers_ & kGroupCipherCcmp) out.push_back(kCipherCcmp);
    if (group_ciphers_ & kGroupCipherTkip) out.push_back(kCipherTkip);
    if (group_ciphers_ & kGroupCipherWep) {
        if (wep_ciphers_ & kWepCipherWep) out.push_back(kCipherWep);
        if (wep_ciphers_ & kWepCipherWep40) out.push_back(kCipherWep40);
        if (wep_ciphers_ & kWepCipherWep104) out.push_back(kCipherWep104);
    }
    if (group_ciphers_ & kGroupCipherNone) out.push_back(kCipherNone);
    return out;
}

void BroadcomBcm4329WlSecurity::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_security_auth_algorithm", auth_algorithm_);
    w.Write<uint32_t>("bcm4329_security_group_ciphers", group_ciphers_);
    w.Write<uint8_t>("bcm4329_security_wep_ciphers", wep_ciphers_);
    for (const uint16_t field : exemption_) w.Write<uint16_t>("bcm4329_security_exemption", field);
}

void BroadcomBcm4329WlSecurity::RestoreState(StateReader& r) {
    r.Read("bcm4329_security_auth_algorithm", auth_algorithm_);
    r.Read("bcm4329_security_group_ciphers", group_ciphers_);
    r.Read("bcm4329_security_wep_ciphers", wep_ciphers_);
    for (uint16_t& field : exemption_) r.Read("bcm4329_security_exemption", field);
}

REGISTER_SERVICE(BroadcomBcm4329WlSecurity);

}
