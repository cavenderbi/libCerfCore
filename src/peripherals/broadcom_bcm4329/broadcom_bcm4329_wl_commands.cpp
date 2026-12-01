#include "broadcom_bcm4329_wl_commands.h"

#include "broadcom_bcm4329_arp_agent.h"
#include "broadcom_bcm4329_chip_common.h"
#include "broadcom_bcm4329_dongle.h"
#include "broadcom_bcm4329_offloads.h"
#include "broadcom_bcm4329_radio.h"
#include "broadcom_bcm4329_sdpcm.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_events.h"
#include "broadcom_bcm4329_wl_join.h"
#include "broadcom_bcm4329_wl_oids.h"
#include "broadcom_bcm4329_wl_scan.h"

#include "../../core/board_parts.h"
#include "../../net/virtual_access_point.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace cerfcore {

namespace {

constexpr uint32_t kCdcHeaderBytes = 16u;
constexpr uint32_t kCdcSet         = 0x02u;
constexpr uint32_t kCdcError       = 0x01u;
constexpr uint32_t kCdcOutLenMask  = 0xFFFFu;

constexpr uint32_t kWlcUp          = 2u;
constexpr uint32_t kWlcGetRadio    = 37u;
constexpr uint32_t kWlcDisassoc    = 52u;
constexpr uint32_t kWlcGetMonitor  = 107u;
constexpr uint32_t kWlcSetMonitor  = 108u;
constexpr char     kMpcIovar[]     = "mpc";
constexpr uint32_t kWlcGetRevInfo  = 98u;
constexpr uint32_t kWlcGetVar      = 262u;
constexpr uint32_t kWlcSetVar      = 263u;

constexpr int32_t kBcmeUnsupported = -23;
constexpr int32_t kBcmeBufTooShort = -14;
constexpr int32_t kBcmeNotAssociated = -17;
constexpr int32_t kBcmeBadAddr     = -21;
constexpr uint8_t kMacGroupBit     = 0x01u;
constexpr char    kLastErrorIovar[] = "bcmerror";

constexpr uint32_t kWlcGetRateset     = 71u;
constexpr uint32_t kWlcGetCurrRateset = 114u;
constexpr uint8_t  kDefaultRates2G20Mhz[] = {
    0x82u, 0x84u, 0x8Bu, 0x0Cu, 0x12u, 0x96u, 0x18u, 0x24u, 0x30u, 0x48u, 0x60u, 0x6Cu,
};

constexpr uint32_t kNdisFailure    = 0xC0000001u;

constexpr uint32_t kWlcGetRate     = 12u;
constexpr uint32_t kWlcSoftReset   = 278u;
constexpr uint32_t kMcs7RateKbps   = 65000u;
constexpr uint32_t kRateUnitKbps   = 500u;
constexpr uint32_t kTopRate        = kMcs7RateKbps / kRateUnitKbps;
constexpr uint8_t  kRateMask       = 0x7Fu;

constexpr uint32_t kWlcGetBssInfo      = 136u;
constexpr uint32_t kBssInfoBufLenBytes = 4u;
constexpr uint32_t kWlcGetBssWpaRsn    = 301u;
constexpr uint32_t kWlcGetBssWpa2Rsn   = 302u;
constexpr uint32_t kRsnParmsBytes      = 12u;
constexpr uint32_t kWlcGetBssBeaconTimestamp = 303u;
constexpr uint32_t kBeaconTimestampBytes     = 8u;
constexpr uint32_t kWlcGetRssi               = 127u;
constexpr uint32_t kRssiBytes                = 4u;

constexpr uint32_t kWlcGetBandStates  = 285u;
constexpr uint32_t kBandStateRecords  = 2u;
constexpr uint32_t kBandStateBytes    = 24u;
constexpr uint32_t kBandType2G        = 2u;
constexpr uint32_t kBandUnit2G        = 0u;
constexpr uint32_t kBandGmodeOffset   = 21u;
constexpr uint32_t kWlcGetBandStatesPi = 299u;
constexpr uint32_t kBandStatePiBytes   = 20u;
constexpr uint8_t  kGmodeAuto         = 1u;

constexpr uint32_t kSdioBusType  = 3u;
constexpr uint32_t kPhyTypeSslpn = 6u;
constexpr uint32_t kRevStub      = 0u;
constexpr uint32_t kRevInfoWords = 16u;

constexpr uint32_t kModelVersion = 0x01000000u;
constexpr char     kModelVersionText[] = "wl0: CERF dongle model version 1.0.0.0\n";

constexpr size_t   kUnmodeledDumpBytes = 16u;

using cerf::le::Bytes32;

}

bool BroadcomBcm4329WlCommands::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlCommands::Boot(const std::vector<std::string>& nvram_vars) {
    emu_.Get<BroadcomBcm4329Offloads>().Reset();
    emu_.Get<BroadcomBcm4329ArpAgent>().Reset();
    emu_.Get<BroadcomBcm4329WlSettings>().Reset();
    emu_.Get<BroadcomBcm4329WlOids>().Reset();
    emu_.Get<BroadcomBcm4329WlScan>().Reset();
    emu_.Get<BroadcomBcm4329Radio>().Reset();
    nvram_ = nvram_vars;
    emu_.Get<BroadcomBcm4329WlEvents>().Reset();
    mac_.fill(0u);
    for (const std::string& var : nvram_) {
        if (ParseMac(var)) {
            perm_mac_ = mac_;
            return;
        }
    }
    emu_.Get<Fatal>().Die("broadcom bcm4329 wl: the downloaded NVRAM carries no macaddr");
}

bool BroadcomBcm4329WlCommands::ParseMac(const std::string& var) {
    constexpr char kPrefix[] = "macaddr=";
    if (var.compare(0, sizeof(kPrefix) - 1u, kPrefix) != 0) return false;
    const char* p = var.c_str() + sizeof(kPrefix) - 1u;
    for (uint32_t i = 0; i < mac_.size(); ++i) {
        char* end = nullptr;
        const unsigned long octet = std::strtoul(p, &end, 16);
        const char expected = i + 1u < mac_.size() ? ':' : '\0';
        if (end == p || octet > 0xFFu || *end != expected) {
            emu_.Get<Fatal>().Die("broadcom bcm4329 wl: NVRAM %s is not a MAC address", var.c_str());
        }
        mac_[i] = static_cast<uint8_t>(octet);
        p = end + 1;
    }
    return true;
}

uint32_t BroadcomBcm4329WlCommands::NvramNumber(const char* name) const {
    const size_t len = std::strlen(name);
    for (const std::string& var : nvram_) {
        if (var.size() > len && var.compare(0, len, name) == 0 && var[len] == '=') {
            return static_cast<uint32_t>(std::strtoul(var.c_str() + len + 1u, nullptr, 0));
        }
    }
    emu_.Get<Fatal>().Die("broadcom bcm4329 wl: the downloaded NVRAM carries no %s", name);
}

std::vector<uint8_t> BroadcomBcm4329WlCommands::Control(const uint8_t* payload, uint32_t bytes) {
    if (bytes < kCdcHeaderBytes) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 wl: control frame of %u bytes is not modeled", bytes);
    }
    const Request request = MakeRequest(cerf::le::U32(payload, 0u), cerf::le::U32(payload, 4u) & kCdcOutLenMask,
                                        cerf::le::U32(payload, 8u),
                                        std::vector<uint8_t>(payload + kCdcHeaderBytes, payload + bytes));
    if (emu_.Get<BroadcomBcm4329WlOids>().IsOid(request.cmd)) return OidControl(request);
    Reply reply = Execute(request);
    if (reply.data.empty()) reply.data = request.data;
    if (reply.data.size() < request.out_len) reply.data.resize(request.out_len, 0u);
    return Response(request, static_cast<uint32_t>(reply.data.size()), static_cast<uint32_t>(reply.status),
                    reply.data);
}

void BroadcomBcm4329WlCommands::SetCurrentMac(const cerf::inet::MacAddress& mac) {
    mac_ = mac;
}

cerf::inet::MacAddress BroadcomBcm4329WlCommands::CurrentMac() const {
    return mac_;
}

uint32_t BroadcomBcm4329WlCommands::LinkRate() const {
    if (!emu_.Get<BroadcomBcm4329WlJoin>().Associated()) return kTopRate;
    const std::vector<uint8_t> ours = CurrentRates();
    uint32_t best = 0u;
    for (uint8_t rate : emu_.Get<VirtualAccessPoint>().Rates()) {
        const uint8_t value = rate & kRateMask;
        if (std::any_of(ours.begin(), ours.end(), [value](uint8_t r) { return (r & kRateMask) == value; })) {
            best = std::max<uint32_t>(best, value);
        }
    }
    return best;
}

uint32_t BroadcomBcm4329WlCommands::PhyType() const {
    return kPhyTypeSslpn;
}

std::vector<uint8_t> BroadcomBcm4329WlCommands::CurrentRates() const {
    return std::vector<uint8_t>(std::begin(kDefaultRates2G20Mhz), std::end(kDefaultRates2G20Mhz));
}

BroadcomBcm4329WlCommands::Request BroadcomBcm4329WlCommands::MakeRequest(uint32_t cmd, uint32_t out_len,
                                                                          uint32_t flags,
                                                                          std::vector<uint8_t> data) const {
    Request request;
    request.cmd     = cmd;
    request.out_len = out_len;
    request.flags   = flags;
    request.set     = (flags & kCdcSet) != 0u;
    request.data    = std::move(data);
    if (cmd == kWlcGetVar || cmd == kWlcSetVar) {
        const auto end = std::find(request.data.begin(), request.data.end(), uint8_t{0});
        request.iovar.assign(request.data.begin(), end);
        if (end != request.data.end()) request.value.assign(end + 1, request.data.end());
    } else {
        request.value = request.data;
    }
    return request;
}

std::vector<uint8_t> BroadcomBcm4329WlCommands::OidControl(const Request& request) {
    auto& oids = emu_.Get<BroadcomBcm4329WlOids>();
    LOG(Periph, "broadcom bcm4329 wl: oid 0x%08X %s\n", request.cmd, request.set ? "set" : "query");
    std::optional<BroadcomBcm4329OidReply> reply =
        request.set ? oids.Set(request.cmd, request.data) : oids.Query(request.cmd, request.out_len);
    if (!reply) {
        const std::optional<uint32_t> wl = oids.PrivateCommand(request.cmd);
        if (!wl) Unmodeled(request);
        const Reply inner = Execute(MakeRequest(*wl, request.out_len, request.flags, request.data));
        reply = BroadcomBcm4329OidReply{};
        if (inner.status != 0) {
            reply->status = kNdisFailure;
        } else if (!request.set) {
            reply->data = inner.data.empty() ? request.data : inner.data;
            reply->data.resize(request.out_len, 0u);
        }
    }
    if (reply->status != 0u) return Response(request, reply->needed, reply->status, {});
    const std::vector<uint8_t>& out = request.set ? request.data : reply->data;
    return Response(request, static_cast<uint32_t>(out.size()), 0u, out);
}

std::vector<uint8_t> BroadcomBcm4329WlCommands::Response(const Request& request, uint32_t len, uint32_t status,
                                                         const std::vector<uint8_t>& payload) const {
    std::vector<uint8_t> response;
    cerf::le::Append32(response, request.cmd);
    cerf::le::Append32(response, len);
    cerf::le::Append32(response, request.flags | (status != 0u ? kCdcError : 0u));
    cerf::le::Append32(response, status);
    response.insert(response.end(), payload.begin(), payload.end());
    return response;
}

BroadcomBcm4329WlCommands::Reply BroadcomBcm4329WlCommands::Execute(const Request& request) {
    LOG(Periph, "broadcom bcm4329 wl: command %u%s%s\n", request.cmd,
        request.iovar.empty() ? "" : " ", request.iovar.c_str());
    switch (request.cmd) {
    case kWlcGetVar:     return GetIovar(request);
    case kWlcSetVar:     return SetIovar(request);
    case kWlcGetRevInfo: return {0, RevInfo()};
    case kWlcUp:         emu_.Get<BroadcomBcm4329Radio>().Up(); return {0, {}};
    case kWlcDisassoc:
        if (emu_.Get<BroadcomBcm4329WlJoin>().Associated()) {
            emu_.Get<BroadcomBcm4329WlJoin>().Disassociate();
            return {0, {}};
        }
        return {emu_.Get<BroadcomBcm4329Radio>().Disassociate(), {}};
    case kWlcGetRadio:   return {0, Bytes32(emu_.Get<BroadcomBcm4329Radio>().Disabled())};
    case kWlcGetMonitor: return {0, Bytes32(emu_.Get<BroadcomBcm4329Radio>().Monitor() ? 1u : 0u)};
    case kWlcSetMonitor: emu_.Get<BroadcomBcm4329Radio>().SetMonitor(ValueWord(request) != 0u); return {0, {}};
    case kWlcGetRate:    return {0, Bytes32(LinkRate())};
    case kWlcGetBssInfo: {
        if (request.out_len < emu_.Get<BroadcomBcm4329Dongle>().BssInfoBytes() + kBssInfoBufLenBytes) {
            return {kBcmeBufTooShort, {}};
        }
        std::vector<uint8_t> out(kBssInfoBufLenBytes, 0u);
        std::copy_n(request.data.begin(), std::min<size_t>(out.size(), request.data.size()), out.begin());
        const std::vector<uint8_t> info = emu_.Get<BroadcomBcm4329WlScan>().BssInfo();
        out.insert(out.end(), info.begin(), info.end());
        return {0, out};
    }
    case kWlcGetBssBeaconTimestamp: {
        auto& join = emu_.Get<BroadcomBcm4329WlJoin>();
        std::vector<uint8_t> out = request.data;
        if (!join.Associated()) return {0, out};
        out.resize(std::max<size_t>(out.size(), kBeaconTimestampBytes), 0u);
        cerf::le::Put64(out.data(), join.BeaconTimestamp());
        return {0, out};
    }
    case kWlcGetRssi: {
        if (request.out_len < kRssiBytes) return {kBcmeBufTooShort, {}};
        if (!emu_.Get<BroadcomBcm4329WlJoin>().Associated()) return {kBcmeNotAssociated, {}};
        std::vector<uint8_t> out = request.data;
        out.resize(std::max<size_t>(out.size(), kRssiBytes), 0u);
        cerf::le::Put32(out.data(), static_cast<uint32_t>(static_cast<int32_t>(
                                        emu_.Get<VirtualAccessPoint>().SignalDbm())));
        return {0, out};
    }
    case kWlcGetBssWpaRsn:
    case kWlcGetBssWpa2Rsn:
    {
        if (request.out_len < kRsnParmsBytes) return {kBcmeBufTooShort, {}};
        std::vector<uint8_t> out = request.data;
        out.resize(std::max<size_t>(out.size(), kRsnParmsBytes), 0u);
        std::fill_n(out.begin(), kRsnParmsBytes, uint8_t{0});
        return {0, out};
    }
    case kWlcSoftReset: {
        if (ValueWord(request) != 0u) {
            emu_.Get<BroadcomBcm4329WlEvents>().Post({.type = BroadcomBcm4329WlEvents::kResetComplete});
        } else {
            emu_.Get<BroadcomBcm4329WlJoin>().SoftReset();
        }
        return {0, {}};
    }
    case kWlcGetBandStatesPi: {
        if (ValueWord(request) != kBandUnit2G) Unmodeled(request);
        std::vector<uint8_t> out(kBandStatePiBytes, 0u);
        cerf::le::Put32(out.data(), kPhyTypeSslpn);
        return {0, out};
    }
    case kWlcGetBandStates: {
        std::vector<uint8_t> out(kBandStateRecords * kBandStateBytes, 0u);
        cerf::le::Put32(out.data(), kBandType2G);
        cerf::le::Put32(out.data() + 4u, kBandUnit2G);
        cerf::le::Put16(out.data() + 8u, static_cast<uint16_t>(kPhyTypeSslpn));
        out[kBandGmodeOffset] = kGmodeAuto;
        return {0, out};
    }
    case kWlcGetRateset:
    case kWlcGetCurrRateset: {
        const std::vector<uint8_t> rates = CurrentRates();
        if (request.out_len < rates.size() + 4u) return {kBcmeBufTooShort, {}};
        std::vector<uint8_t> out = Bytes32(static_cast<uint32_t>(rates.size()));
        out.insert(out.end(), rates.begin(), rates.end());
        return {0, out};
    }
    default:             break;
    }
    if (auto reply = emu_.Get<BroadcomBcm4329WlSettings>().Command(request.cmd, request.value)) {
        return *reply;
    }
    Unmodeled(request);
}

BroadcomBcm4329WlCommands::Reply BroadcomBcm4329WlCommands::GetIovar(const Request& request) {
    if (request.iovar == "cur_etheraddr") return {0, std::vector<uint8_t>(mac_.begin(), mac_.end())};
    if (request.iovar == "perm_etheraddr") {
        return {0, std::vector<uint8_t>(perm_mac_.begin(), perm_mac_.end())};
    }
    if (request.iovar == "ver") {
        return {0, std::vector<uint8_t>(kModelVersionText, kModelVersionText + sizeof(kModelVersionText))};
    }
    if (request.iovar == "event_msgs") return {0, emu_.Get<BroadcomBcm4329WlEvents>().Mask()};
    if (request.iovar == "bandunit") return {0, Bytes32(kBandUnit2G)};
    if (request.iovar == kMpcIovar) return {0, Bytes32(emu_.Get<BroadcomBcm4329Radio>().Mpc() ? 1u : 0u)};
    auto& scan = emu_.Get<BroadcomBcm4329WlScan>();
    if (scan.HandlesIovar(request.iovar)) return scan.Get(request.iovar, request.value);
    if (auto reply = emu_.Get<BroadcomBcm4329ArpAgent>().GetIovar(request.iovar, request.out_len)) return *reply;
    if (auto reply = emu_.Get<BroadcomBcm4329WlJoin>().GetIovar(request.iovar, request.out_len)) return *reply;
    if (auto reply = emu_.Get<BroadcomBcm4329WlSettings>().GetIovar(request.iovar)) return *reply;
    return Unsupported(request);
}

BroadcomBcm4329WlCommands::Reply BroadcomBcm4329WlCommands::SetIovar(const Request& request) {
    if (request.iovar == kLastErrorIovar) return {kBcmeUnsupported, {}};
    auto& offloads = emu_.Get<BroadcomBcm4329Offloads>();
    if (offloads.Handles(request.iovar)) {
        offloads.Set(request.iovar, request.value);
        return {0, {}};
    }
    if (auto reply = emu_.Get<BroadcomBcm4329ArpAgent>().SetIovar(request.iovar, request.value)) return *reply;
    auto& sdpcm = emu_.Get<BroadcomBcm4329Sdpcm>();
    if (sdpcm.HandlesBusIovar(request.iovar)) {
        sdpcm.SetBusIovar(request.iovar, request.value);
        return {0, {}};
    }
    if (request.iovar == "cur_etheraddr") {
        if (request.value.size() < mac_.size()) Unmodeled(request);
        if ((request.value[0] & kMacGroupBit) != 0u) return {kBcmeBadAddr, {}};
        std::copy_n(request.value.begin(), mac_.size(), mac_.begin());
        return {0, {}};
    }
    if (request.iovar == "event_msgs") {
        if (!emu_.Get<BroadcomBcm4329WlEvents>().SetMask(request.value)) Unmodeled(request);
        return {0, {}};
    }
    if (request.iovar == kMpcIovar) {
        if (request.value.size() < 4u) Unmodeled(request);
        emu_.Get<BroadcomBcm4329Radio>().SetMpc(cerf::le::U32(request.value.data(), 0u) != 0u);
        return {0, {}};
    }
    auto& scan = emu_.Get<BroadcomBcm4329WlScan>();
    if (scan.HandlesIovar(request.iovar)) return scan.Set(request.iovar, request.value);
    if (auto reply = emu_.Get<BroadcomBcm4329WlSettings>().SetIovar(request.iovar, request.value)) {
        return *reply;
    }
    return Unsupported(request);
}

BroadcomBcm4329WlCommands::Reply BroadcomBcm4329WlCommands::Unsupported(const Request& request) const {
    if (emu_.Get<BroadcomBcm4329Dongle>().FirmwareCarriesName(request.iovar)) Unmodeled(request);
    LOG(Periph, "broadcom bcm4329 wl: iovar %s is not in the downloaded firmware\n",
        request.iovar.c_str());
    return {kBcmeUnsupported, {}};
}

uint32_t BroadcomBcm4329WlCommands::ValueWord(const Request& request) const {
    return request.value.size() >= 4u ? cerf::le::U32(request.value.data(), 0u) : 0u;
}

std::vector<uint8_t> BroadcomBcm4329WlCommands::RevInfo() const {
    const uint32_t chip_id = emu_.Get<BroadcomBcm4329ChipCommon>().Read(0u);
    const uint32_t words[kRevInfoWords] = {
        NvramNumber("vendid"), NvramNumber("devid"), kRevStub, (chip_id >> 16) & 0xFu, kRevStub,
        NvramNumber("boardtype"), kRevStub, NvramNumber("boardrev"), kModelVersion, kRevStub,
        kSdioBusType, chip_id & 0xFFFFu, kPhyTypeSslpn, kRevStub, kRevStub, (chip_id >> 20) & 0xFu,
    };
    std::vector<uint8_t> out;
    for (uint32_t w : words) cerf::le::Append32(out, w);
    return out;
}

void BroadcomBcm4329WlCommands::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_wl_nvram_vars", static_cast<uint32_t>(nvram_.size()));
    for (const std::string& var : nvram_) {
        w.Write<uint32_t>("bcm4329_wl_nvram_bytes", static_cast<uint32_t>(var.size()));
        w.WriteBytes("bcm4329_wl_nvram", var.data(), var.size());
    }
    w.WriteBytes("bcm4329_wl_mac", mac_.data(), mac_.size());
    w.WriteBytes("bcm4329_wl_perm_mac", perm_mac_.data(), perm_mac_.size());
    emu_.Get<BroadcomBcm4329WlEvents>().SaveState(w);
    emu_.Get<BroadcomBcm4329Radio>().SaveState(w);
    emu_.Get<BroadcomBcm4329WlSettings>().SaveState(w);
    emu_.Get<BroadcomBcm4329WlOids>().SaveState(w);
    emu_.Get<BroadcomBcm4329WlScan>().SaveState(w);
}

void BroadcomBcm4329WlCommands::RestoreState(StateReader& r) {
    uint32_t count = 0u;
    r.Read("bcm4329_wl_nvram_vars", count);
    nvram_.assign(count, std::string());
    for (std::string& var : nvram_) {
        uint32_t bytes = 0u;
        r.Read("bcm4329_wl_nvram_bytes", bytes);
        var.resize(bytes);
        r.ReadBytes("bcm4329_wl_nvram", var.data(), var.size());
    }
    r.ReadBytes("bcm4329_wl_mac", mac_.data(), mac_.size());
    r.ReadBytes("bcm4329_wl_perm_mac", perm_mac_.data(), perm_mac_.size());
    emu_.Get<BroadcomBcm4329WlEvents>().RestoreState(r);
    emu_.Get<BroadcomBcm4329Radio>().RestoreState(r);
    emu_.Get<BroadcomBcm4329WlSettings>().RestoreState(r);
    emu_.Get<BroadcomBcm4329WlOids>().RestoreState(r);
    emu_.Get<BroadcomBcm4329WlScan>().RestoreState(r);
}

void BroadcomBcm4329WlCommands::Unmodeled(const Request& request) const {
    char head[3u * kUnmodeledDumpBytes + 1u] = {};
    const size_t dump = std::min<size_t>(request.value.size(), kUnmodeledDumpBytes);
    for (size_t i = 0; i < dump; ++i) {
        std::snprintf(head + 3u * i, sizeof(head) - 3u * i, "%02X ", request.value[i]);
    }
    emu_.Get<Fatal>().Die(
        "broadcom bcm4329 wl: command 0x%08X%s%s %s (flags 0x%08X, %u data bytes [%s], out len %u) is not "
        "modeled",
        request.cmd, request.iovar.empty() ? "" : " iovar ", request.iovar.c_str(),
        request.set ? "set" : "get", request.flags, static_cast<unsigned>(request.data.size()), head,
        request.out_len);
}

REGISTER_SERVICE(BroadcomBcm4329WlCommands);

}
