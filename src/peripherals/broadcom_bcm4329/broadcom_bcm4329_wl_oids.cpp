#include "broadcom_bcm4329_wl_oids.h"

#include "broadcom_bcm4329_chanspec.h"
#include "broadcom_bcm4329_dongle.h"
#include "broadcom_bcm4329_oid_tree.h"
#include "broadcom_bcm4329_radio.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_commands.h"
#include "broadcom_bcm4329_wl_join.h"
#include "broadcom_bcm4329_wl_keys.h"
#include "broadcom_bcm4329_wl_security.h"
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

using namespace bcm4329_ndis;

constexpr uint32_t kOidThreshold     = 0x10100u;
constexpr uint32_t kPrivateOidBase   = 0xFFE41420u;

constexpr uint32_t kNdisNotAcceptedMode = 0xC0010004u;
constexpr uint8_t  kListRevision        = 1u;

constexpr uint32_t kOidDot11CurrentOperationMode   = 0x0D010308u;
constexpr uint32_t kOperationModeBytes             = 8u;
constexpr uint32_t kOperationModeExtensibleStation = 0x00000004u;
constexpr uint32_t kOperationModeNetworkMonitor    = 0x80000000u;

constexpr uint32_t kOidDot11PowerMgmtRequest = 0x0E01017Bu;
constexpr uint32_t kPowerLevelBytes          = 4u;
constexpr uint32_t kPowerSavingNone          = 0u;
constexpr uint32_t kPowerSavingFast          = 8u;
constexpr uint32_t kPowerSavingMax           = 16u;
constexpr uint32_t kPowerSavingMaximum       = 24u;
constexpr uint32_t kWlcSetPm                 = 86u;
constexpr uint32_t kPmOff                    = 0u;
constexpr uint32_t kPmFast                   = 2u;

constexpr uint32_t kOidDot11NicPowerState      = 0x0D010311u;
constexpr uint32_t kRegisterShiftMask          = 0xFFu;
constexpr uint32_t kOidDot11OperationalRateSet = 0x0D01031Au;
constexpr uint32_t kRateSetBytes               = 0x84u;
constexpr uint8_t  kRateValueMask              = 0x7Fu;

constexpr uint32_t kOidDot11HardwarePhyState      = 0x0E010190u;
constexpr uint32_t kRadioHardwareOff              = 0x2u;
constexpr uint32_t kPhyIdAny                      = 0xFFFFFFFFu;
constexpr uint32_t kOidDot11DesiredPhyList        = 0x0E010191u;
constexpr uint32_t kPhyListMinBytes               = 15u;
constexpr uint32_t kOidDot11CurrentPhyId          = 0x0E010192u;
constexpr uint32_t kPhyIdBytes                    = 4u;
constexpr uint32_t kOidDot11MediaStreamingEnabled = 0x0E010193u;

constexpr uint32_t kOidDot11DesiredSsidList = 0x0E01017Cu;
constexpr uint32_t kSsidListBytes           = 0x30u;
constexpr uint32_t kSsidListEntriesOffset   = 4u;
constexpr uint32_t kSsidListLengthOffset    = 12u;
constexpr uint32_t kSsidListSsidOffset      = 16u;
constexpr uint32_t kDesiredSsidAny          = 0x21u;

constexpr uint32_t kOidDot11ExcludedMacList  = 0x0E01017Du;
constexpr uint32_t kMacListMinBytes          = 8u;
constexpr uint32_t kMacListBytes             = 0x14u;
constexpr uint32_t kMacListEntriesOffset     = 4u;
constexpr uint32_t kMacListFirstOffset       = 12u;
constexpr uint32_t kMacListMaxEntries        = 4u;
constexpr uint32_t kMacModeDisabled          = 0u;
constexpr uint32_t kMacModeDeny              = 1u;
constexpr uint32_t kMacModeAllow             = 2u;

constexpr uint32_t kOidDot11Connect    = 0x0E010181u;
constexpr uint32_t kOidDot11Disconnect = 0x0E01018Eu;

constexpr uint32_t kOidDot11DesiredBssType = 0x0E01017Fu;
constexpr uint32_t kDesiredBssTypeBytes    = 4u;
constexpr uint32_t kBssTypeInfrastructure  = 1u;
constexpr uint32_t kBssTypeIndependent     = 2u;
constexpr uint32_t kWlcSetInfra            = 20u;
constexpr uint8_t  kPhyStateUnset          = 0xFFu;
constexpr uint32_t kResetDefaultMibOffset  = 10u;
constexpr char     kMediaStreamMode[]      = "media_stream_mode";

constexpr uint32_t kOidDot11Statistics      = 0x0E020183u;
constexpr uint32_t kStatisticsBytes         = 0x18Cu;
constexpr uint32_t kStatisticsUnknownOffset = 4u;
constexpr uint32_t kStatisticsUnknownEnd    = 0x14u;

constexpr uint32_t kOidDot11ResetRequest = 0x0D010310u;
constexpr uint32_t kResetRequestBytes    = 12u;
constexpr uint32_t kResetTypePhyAndMac   = 3u;
constexpr uint32_t kResetMacOffset       = 4u;

constexpr uint32_t kWlcGetNbands   = 284u;
constexpr uint32_t kWlcSetOidPhy   = 289u;
constexpr uint32_t kWlcGetDesiredSsid = 291u;
constexpr uint32_t kWlcGetChanspec = 292u;
constexpr uint32_t kWlcSetPhyState = 294u;
constexpr uint32_t kWlcGetIntDisassoc = 304u;
constexpr uint8_t  kInternalDisassocClear = 0u;

constexpr uint32_t kBandCount = 1u;

constexpr uint16_t kDefaultChannel  = 1u;
constexpr uint16_t kDefaultChanspec = kDefaultChannel | kBcm4329Chanspec2G20Mhz;

using cerf::le::Bytes32;

bool Listed(const uint32_t* begin, const uint32_t* end, uint32_t oid) {
    return std::find(begin, end, oid) != end;
}

std::optional<BroadcomBcm4329OidReply> NativeQueryOutsideModel(uint32_t oid) {
    if (Listed(std::begin(kFirmwareQueryNotSupported), std::end(kFirmwareQueryNotSupported), oid)) {
        return BroadcomBcm4329OidReply{bcm4329_ndis::kNotSupported, {}, 0u};
    }
    if (Listed(std::begin(kFirmwareQueryOids), std::end(kFirmwareQueryOids), oid)) return std::nullopt;
    return BroadcomBcm4329OidReply{bcm4329_ndis::kInvalidOid, {}, 0u};
}

}

bool BroadcomBcm4329WlOids::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlOids::Reset() {
    chanspec_ = kDefaultChanspec;
    oid_phy_.fill(0u);
    phy_state_.fill(kPhyStateUnset);
    current_phy_id_ = 0u;
    operation_mode_ = 0u;
    desired_ssid_length_ = kDesiredSsidAny;
    desired_ssid_.fill(0u);
    emu_.Get<BroadcomBcm4329WlSecurity>().Reset();
    emu_.Get<BroadcomBcm4329WlKeys>().Reset();
    emu_.Get<BroadcomBcm4329WlJoin>().Reset();
    MibDefaults();
}

bool BroadcomBcm4329WlOids::IsOid(uint32_t cmd) const {
    return cmd > kOidThreshold;
}

std::optional<uint32_t> BroadcomBcm4329WlOids::PrivateCommand(uint32_t oid) const {
    const uint32_t cmd = oid - kPrivateOidBase;
    if (cmd >= emu_.Get<BroadcomBcm4329Dongle>().PrivateOidCount()) return std::nullopt;
    return cmd;
}

std::optional<BroadcomBcm4329OidReply> BroadcomBcm4329WlOids::Query(uint32_t oid, uint32_t out_len) const {
    if (auto reply = emu_.Get<BroadcomBcm4329WlSecurity>().Query(oid, out_len)) return reply;
    if (oid == kOidDot11Statistics) return Written(Statistics(), out_len);
    if (oid == kOidDot11CurrentPhyId) return Written(Bytes32(current_phy_id_), out_len);
    if (oid == kOidDot11OperationalRateSet) {
        const std::vector<uint8_t> rates = emu_.Get<BroadcomBcm4329WlCommands>().CurrentRates();
        std::vector<uint8_t> data(kRateSetBytes, 0u);
        cerf::le::Put32(data.data(), static_cast<uint32_t>(rates.size()));
        for (size_t i = 0; i < rates.size(); ++i) data[4u + i] = rates[i] & kRateValueMask;
        return Written(std::move(data), out_len);
    }
    if (oid == kOidDot11NicPowerState) {
        const uint32_t phy_state = cerf::le::U32(phy_state_.data(), 0u);
        const uint32_t shift = current_phy_id_ & kRegisterShiftMask;
        const bool on = shift < 32u && ((phy_state >> shift) & 1u) != 0u;
        return Written({static_cast<uint8_t>(on ? 1u : 0u)}, out_len);
    }
    if (oid == kOidDot11HardwarePhyState) {
        const uint32_t radio = emu_.Get<BroadcomBcm4329Radio>().Disabled();
        return Written({static_cast<uint8_t>((radio & kRadioHardwareOff) == 0u ? 1u : 0u)}, out_len);
    }
    if (oid == kOidDot11DesiredPhyList) return Written(AlgorithmList({kPhyIdAny}), out_len);
    if (oid == kOidDot11MediaStreamingEnabled) {
        const std::optional<BroadcomBcm4329WlReply> mode =
            emu_.Get<BroadcomBcm4329WlSettings>().GetIovar(kMediaStreamMode);
        return Written({mode->data[0]}, out_len);
    }
    if (oid == kOidDot11DesiredBssType) {
        return Written(Bytes32(desired_infra_ != 0u ? kBssTypeInfrastructure : kBssTypeIndependent), out_len);
    }
    const std::optional<uint32_t> cmd = PrivateCommand(oid);
    if (!cmd) return NativeQueryOutsideModel(oid);
    switch (*cmd) {
    case kWlcGetChanspec: {
        std::vector<uint8_t> data(2u);
        cerf::le::Put16(data.data(), chanspec_);
        return Written(std::move(data), out_len);
    }
    case kWlcGetNbands:
        return Written(Bytes32(kBandCount), out_len);
    case kWlcGetIntDisassoc:
        return Written({kInternalDisassocClear}, out_len);
    case kWlcGetDesiredSsid: {
        std::vector<uint8_t> data = Bytes32(desired_ssid_length_);
        data.insert(data.end(), desired_ssid_.begin(), desired_ssid_.end());
        return Written(std::move(data), out_len);
    }
    default:
        return std::nullopt;
    }
}

std::optional<BroadcomBcm4329OidReply> BroadcomBcm4329WlOids::Set(uint32_t oid, const std::vector<uint8_t>& in) {
    if (auto reply = emu_.Get<BroadcomBcm4329WlSecurity>().Set(oid, in, desired_infra_)) return reply;
    if (auto reply = emu_.Get<BroadcomBcm4329WlKeys>().Set(oid, in, desired_infra_)) return reply;
    if (oid == kOidDot11ResetRequest) return ResetRequest(in);
    if (oid == kOidDot11CurrentOperationMode) return SetOperationMode(in);
    if (oid == kOidDot11DesiredBssType) return SetDesiredBssType(in);
    if (oid == kOidDot11DesiredSsidList) return SetDesiredSsidList(in);
    if (oid == kOidDot11ExcludedMacList) return SetExcludedMacList(in);
    if (oid == kOidDot11Connect) {
        std::vector<uint8_t> ssid(desired_ssid_length_, 0u);
        std::copy_n(desired_ssid_.begin(), std::min<size_t>(ssid.size(), desired_ssid_.size()), ssid.begin());
        return emu_.Get<BroadcomBcm4329WlJoin>().Connect(desired_infra_, ssid);
    }
    if (oid == kOidDot11Disconnect) return emu_.Get<BroadcomBcm4329WlJoin>().Disconnect();
    if (oid == kOidDot11PowerMgmtRequest) {
        if (in.size() != kPowerLevelBytes) return BroadcomBcm4329OidReply{kInvalidLength, {}, kPowerLevelBytes};
        const uint32_t level = cerf::le::U32(in.data(), 0u);
        if (level != kPowerSavingNone && level != kPowerSavingFast && level != kPowerSavingMax &&
            level != kPowerSavingMaximum) {
            return BroadcomBcm4329OidReply{kNotSupported, {}, 0u};
        }
        emu_.Get<BroadcomBcm4329WlSettings>().SetWord(kWlcSetPm, level == kPowerSavingNone ? kPmOff : kPmFast);
        return BroadcomBcm4329OidReply{};
    }
    if (oid == kOidDot11DesiredPhyList) {
        if (in.size() <= kPhyListMinBytes) return BroadcomBcm4329OidReply{kInvalidData, {}, 0u};
        return BroadcomBcm4329OidReply{};
    }
    if (oid == kOidDot11MediaStreamingEnabled) {
        if (in.empty()) return BroadcomBcm4329OidReply{kInvalidLength, {}, 1u};
        emu_.Get<BroadcomBcm4329WlSettings>().SetIovar(kMediaStreamMode, Bytes32(in[0]));
        return BroadcomBcm4329OidReply{};
    }
    if (oid == kOidDot11CurrentPhyId) {
        if (in.size() < kPhyIdBytes) return BroadcomBcm4329OidReply{kInvalidLength, {}, kPhyIdBytes};
        current_phy_id_ = cerf::le::U32(in.data(), 0u);
        LOG(Periph, "broadcom bcm4329 wl: dot11 current phy id %u\n", current_phy_id_);
        return BroadcomBcm4329OidReply{};
    }
    const std::optional<uint32_t> cmd = PrivateCommand(oid);
    if (!cmd) return std::nullopt;
    switch (*cmd) {
    case kWlcSetOidPhy:
        Copy(oid_phy_.data(), static_cast<uint32_t>(oid_phy_.size()), in, oid);
        return BroadcomBcm4329OidReply{};
    case kWlcSetPhyState:
        Copy(phy_state_.data(), static_cast<uint32_t>(phy_state_.size()), in, oid);
        return BroadcomBcm4329OidReply{};
    default:
        return std::nullopt;
    }
}

BroadcomBcm4329OidReply BroadcomBcm4329WlOids::ResetRequest(const std::vector<uint8_t>& in) {
    if (in.size() != kResetRequestBytes) return {kInvalidLength, {}, kResetRequestBytes};
    if (cerf::le::U32(in.data(), 0u) != kResetTypePhyAndMac) return {kInvalidData, {}, 0u};
    emu_.Get<BroadcomBcm4329WlKeys>().ResetDefaultKeyId();
    cerf::inet::MacAddress mac{};
    std::copy_n(in.begin() + kResetMacOffset, mac.size(), mac.begin());
    if (std::any_of(mac.begin(), mac.end(), [](uint8_t b) { return b != 0u; })) {
        emu_.Get<BroadcomBcm4329WlCommands>().SetCurrentMac(mac);
    }
    if (in[kResetDefaultMibOffset] != 0u) {
        emu_.Get<BroadcomBcm4329WlSettings>().SetIovar(kMediaStreamMode, Bytes32(0u));
        MibDefaults();
    }
    emu_.Get<BroadcomBcm4329WlJoin>().EndConnect();
    LOG(Periph, "broadcom bcm4329 wl: dot11 reset\n");
    return {};
}

BroadcomBcm4329OidReply BroadcomBcm4329WlOids::SetOperationMode(const std::vector<uint8_t>& in) {
    if (in.size() != kOperationModeBytes) return {kInvalidLength, {}, kOperationModeBytes};
    const uint32_t mode = cerf::le::U32(in.data(), 4u);
    if (mode != kOperationModeNetworkMonitor && mode != kOperationModeExtensibleStation) {
        return {kNdisNotAcceptedMode, {}, 0u};
    }
    emu_.Get<BroadcomBcm4329Radio>().SetMonitor(mode == kOperationModeNetworkMonitor);
    operation_mode_ = mode;
    LOG(Periph, "broadcom bcm4329 wl: dot11 operation mode 0x%08X\n", mode);
    return {};
}

BroadcomBcm4329OidReply BroadcomBcm4329WlOids::SetDesiredBssType(const std::vector<uint8_t>& in) {
    if (in.size() != kDesiredBssTypeBytes) return {kInvalidLength, {}, kDesiredBssTypeBytes};
    const uint32_t type = cerf::le::U32(in.data(), 0u);
    uint32_t infra = 0u;
    if (type == kBssTypeInfrastructure) {
        infra = 1u;
    } else if (type != kBssTypeIndependent) {
        return {kInvalidData, {}, 0u};
    }
    SetInfra(infra);
    emu_.Get<BroadcomBcm4329WlSecurity>().Defaults(infra);
    return {};
}

BroadcomBcm4329OidReply BroadcomBcm4329WlOids::SetDesiredSsidList(const std::vector<uint8_t>& in) {
    if (in.size() < kSsidListBytes) return {kInvalidLength, {}, kSsidListBytes};
    if (!ObjectHeaderMatches(in, kListRevision, kSsidListBytes)) return {kInvalidData, {}, 0u};
    const uint32_t entries = cerf::le::U32(in.data(), kSsidListEntriesOffset);
    if (entries > 1u) return {kInvalidLength, {}, kDefaultNeeded};
    if (entries == 0u) {
        desired_ssid_length_ = kDesiredSsidAny;
        return {};
    }
    const uint32_t length = cerf::le::U32(in.data(), kSsidListLengthOffset);
    desired_ssid_length_ = length;
    if (length > desired_ssid_.size()) return {kInvalidLength, {}, kDefaultNeeded};
    std::copy_n(in.begin() + kSsidListSsidOffset, length, desired_ssid_.begin());
    LOG(Periph, "broadcom bcm4329 wl: dot11 desired ssid of %u bytes\n", length);
    return {};
}

BroadcomBcm4329OidReply BroadcomBcm4329WlOids::SetExcludedMacList(const std::vector<uint8_t>& in) {
    if (in.size() < kMacListMinBytes) return {kInvalidLength, {}, kMacListMinBytes};
    if (!ObjectHeaderMatches(in, kListRevision, kMacListBytes)) return {kInvalidData, {}, 0u};
    const uint32_t entries = cerf::le::U32(in.data(), kMacListEntriesOffset);
    if (entries > kMacListMaxEntries) return {kInvalidLength, {}, kDefaultNeeded};
    const uint32_t needed = entries * 6u + kMacListFirstOffset;
    if (in.size() < needed) return {kInvalidLength, {}, needed};
    auto& join = emu_.Get<BroadcomBcm4329WlJoin>();
    if (entries == 0u) {
        join.SetMacFilter(kMacModeDisabled, {});
        return {};
    }
    std::vector<BroadcomBcm4329WlJoin::MacAddress> list(entries);
    bool broadcast = false;
    for (uint32_t i = 0; i < entries; ++i) {
        std::copy_n(in.begin() + kMacListFirstOffset + i * 6u, 6u, list[i].begin());
        if (std::all_of(list[i].begin(), list[i].end(), [](uint8_t b) { return b == 0xFFu; })) broadcast = true;
    }
    if (broadcast) {
        if (entries != 1u) return {kInvalidLength, {}, kDefaultNeeded};
        join.SetMacFilter(kMacModeAllow, {});
        return {};
    }
    join.SetMacFilter(kMacModeDeny, std::move(list));
    return {};
}

void BroadcomBcm4329WlOids::SetInfra(uint32_t infra) {
    emu_.Get<BroadcomBcm4329WlSettings>().SetWord(kWlcSetInfra, infra);
    desired_infra_ = infra;
}

void BroadcomBcm4329WlOids::MibDefaults() {
    SetInfra(1u);
    emu_.Get<BroadcomBcm4329WlSecurity>().Defaults(1u);
}

std::vector<uint8_t> BroadcomBcm4329WlOids::Statistics() const {
    std::vector<uint8_t> out(kStatisticsBytes, 0u);
    out[0] = kObjectTypeDefault;
    out[1] = kListRevision;
    cerf::le::Put16(out.data() + 2u, static_cast<uint16_t>(kStatisticsBytes));
    std::fill(out.begin() + kStatisticsUnknownOffset, out.begin() + kStatisticsUnknownEnd, uint8_t{0xFFu});
    return out;
}

void BroadcomBcm4329WlOids::Copy(uint8_t* dst, uint32_t bytes, const std::vector<uint8_t>& in,
                                 uint32_t oid) const {
    if (in.size() < bytes) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 wl: oid 0x%08X set with %u of %u bytes is not modeled", oid,
                              static_cast<unsigned>(in.size()), bytes);
    }
    std::copy_n(in.begin(), bytes, dst);
}

void BroadcomBcm4329WlOids::SaveState(StateWriter& w) {
    w.Write<uint16_t>("bcm4329_oid_chanspec", chanspec_);
    w.WriteBytes("bcm4329_oid_phy", oid_phy_.data(), oid_phy_.size());
    w.WriteBytes("bcm4329_oid_phy_state", phy_state_.data(), phy_state_.size());
    w.Write<uint32_t>("bcm4329_oid_current_phy_id", current_phy_id_);
    w.Write<uint32_t>("bcm4329_oid_desired_infra", desired_infra_);
    w.Write<uint32_t>("bcm4329_oid_operation_mode", operation_mode_);
    w.Write<uint32_t>("bcm4329_oid_desired_ssid_length", desired_ssid_length_);
    w.WriteBytes("bcm4329_oid_desired_ssid", desired_ssid_.data(), desired_ssid_.size());
    emu_.Get<BroadcomBcm4329WlSecurity>().SaveState(w);
    emu_.Get<BroadcomBcm4329WlKeys>().SaveState(w);
    emu_.Get<BroadcomBcm4329WlJoin>().SaveState(w);
}

void BroadcomBcm4329WlOids::RestoreState(StateReader& r) {
    r.Read("bcm4329_oid_chanspec", chanspec_);
    r.ReadBytes("bcm4329_oid_phy", oid_phy_.data(), oid_phy_.size());
    r.ReadBytes("bcm4329_oid_phy_state", phy_state_.data(), phy_state_.size());
    r.Read("bcm4329_oid_current_phy_id", current_phy_id_);
    r.Read("bcm4329_oid_desired_infra", desired_infra_);
    r.Read("bcm4329_oid_operation_mode", operation_mode_);
    r.Read("bcm4329_oid_desired_ssid_length", desired_ssid_length_);
    r.ReadBytes("bcm4329_oid_desired_ssid", desired_ssid_.data(), desired_ssid_.size());
    emu_.Get<BroadcomBcm4329WlSecurity>().RestoreState(r);
    emu_.Get<BroadcomBcm4329WlKeys>().RestoreState(r);
    emu_.Get<BroadcomBcm4329WlJoin>().RestoreState(r);
}

REGISTER_SERVICE(BroadcomBcm4329WlOids);

}
