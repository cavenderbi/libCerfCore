#include "broadcom_bcm4329_wl_scan.h"

#include "broadcom_bcm4329_chanspec.h"
#include "broadcom_bcm4329_dongle.h"
#include "broadcom_bcm4329_radio.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_events.h"
#include "broadcom_bcm4329_wl_join.h"

#include "../../core/board_parts.h"
#include "../../net/ipv4_packet.h"
#include "../../net/virtual_access_point.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/hibernation.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <cstring>

namespace cerfcore {

namespace {

constexpr char kIscan[]        = "iscan";
constexpr char kIscanResults[] = "iscanresults";

constexpr uint32_t kIscanVersion       = 1u;
constexpr uint32_t kActionStart        = 1u;
constexpr uint32_t kActionAbort        = 3u;
constexpr uint32_t kScanDurationOffset = 6u;
constexpr uint32_t kScanParamsOffset   = 8u;
constexpr uint32_t kSsidBytes          = 36u;
constexpr uint32_t kSsidMax            = 32u;
constexpr uint32_t kBssidOffset        = kScanParamsOffset + kSsidBytes;
constexpr uint32_t kBssidBytes         = static_cast<uint32_t>(cerf::inet::kEthMacSize);
constexpr uint32_t kBssTypeOffset      = kBssidOffset + kBssidBytes;
constexpr uint32_t kScanTypeOffset     = kBssTypeOffset + 1u;
constexpr uint32_t kActiveTimeOffset   = kScanParamsOffset + 48u;
constexpr uint32_t kChannelNumOffset   = kScanParamsOffset + 60u;
constexpr uint32_t kChannelListOffset  = kScanParamsOffset + 64u;
constexpr uint32_t kChannelCountMask   = 0xFFFFu;
constexpr uint32_t kSsidCountShift     = 16u;
constexpr uint32_t kChanspecChannelMask = 0xFFu;
constexpr int8_t   kBssTypeIndependent = 0;
constexpr int8_t   kBssTypeInfra       = 1;
constexpr int8_t   kBssTypeAny         = 2;

constexpr uint8_t  kScanTypeActive     = 0u;
constexpr int32_t  kDwellDefault       = -1;
constexpr uint32_t kAllChannelsStub    = 14u;
constexpr int64_t  kNsPerMs            = 1000000;
constexpr int32_t  kBcmeNotReady       = -25;

constexpr uint32_t kWlcGetScanChannelTime = 184u;
constexpr uint32_t kWlcGetScanUnassocTime = 186u;

constexpr uint32_t kResultsHeaderBytes = 16u;
constexpr uint32_t kResultsFixedBytes  = 12u;
constexpr uint32_t kStatusSuccess      = 0u;
constexpr uint32_t kStatusAborted      = 3u;

constexpr uint32_t kBssInfoSnrOffset   = 124u;
constexpr uint32_t kBssInfoSnrBytes    = 2u;
constexpr uint32_t kBssInfoRatesMax    = 16u;
constexpr uint32_t kBssInfoAlign       = 4u;

bool AllBytes(const std::vector<uint8_t>& value, uint32_t offset, uint32_t bytes, uint8_t b) {
    return std::all_of(value.begin() + offset, value.begin() + offset + bytes, [b](uint8_t x) { return x == b; });
}

}

bool BroadcomBcm4329WlScan::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlScan::OnReady() {
    done_ = &emu_.Get<ExternalDeviceClock>().AddTimer([this] { Complete(); });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] { emu_.Get<ExternalDeviceClock>().ResumeTimer(*done_); });
}

void BroadcomBcm4329WlScan::Reset() {
    Stop();
    results_pending_ = false;
    found_           = false;
    results_status_  = kStatusSuccess;
}

void BroadcomBcm4329WlScan::Stop() {
    emu_.Get<ExternalDeviceClock>().Disarm(*done_);
    scanning_ = false;
}

bool BroadcomBcm4329WlScan::Scanning() const {
    return scanning_;
}

void BroadcomBcm4329WlScan::Abort() {
    if (!scanning_) return;
    emu_.Get<ExternalDeviceClock>().Disarm(*done_);
    End(kStatusAborted);
}

void BroadcomBcm4329WlScan::Complete() {
    End(kStatusSuccess);
}

void BroadcomBcm4329WlScan::End(uint32_t results_status) {
    using Events = BroadcomBcm4329WlEvents;
    scanning_        = false;
    results_pending_ = true;
    results_status_  = results_status;
    emu_.Get<BroadcomBcm4329Radio>().Release();
    LOG(Periph, "broadcom bcm4329 wl: iscan %s, %u networks\n",
        results_status == kStatusSuccess ? "complete" : "aborted", found_ ? 1u : 0u);
    emu_.Get<Events>().Post({.type   = Events::kScanComplete,
                             .status = results_status == kStatusSuccess ? 0u : Events::kStatusAbort});
}

bool BroadcomBcm4329WlScan::HandlesIovar(const std::string& name) const {
    return name == kIscan || name == kIscanResults;
}

BroadcomBcm4329WlReply BroadcomBcm4329WlScan::Set(const std::string& name, const std::vector<uint8_t>& value) {
    if (name != kIscan) Unmodeled("set of iovar iscanresults", static_cast<uint32_t>(value.size()));
    return StartIscan(value);
}

BroadcomBcm4329WlReply BroadcomBcm4329WlScan::Get(const std::string& name, const std::vector<uint8_t>& value) {
    if (name != kIscanResults) Unmodeled("get of iovar iscan", static_cast<uint32_t>(value.size()));
    return Results(value);
}

BroadcomBcm4329WlReply BroadcomBcm4329WlScan::StartIscan(const std::vector<uint8_t>& value) {
    if (value.size() < kChannelListOffset) Unmodeled("iscan parameters of bytes", static_cast<uint32_t>(value.size()));
    const uint32_t version = cerf::le::U32(value.data(), 0u);
    if (version != kIscanVersion) Unmodeled("iscan version", version);
    const uint32_t action = cerf::le::U16(value.data(), 4u);
    if (action == kActionAbort) {
        Abort();
        return {0, {}};
    }
    if (action != kActionStart) Unmodeled("iscan action", action);
    if (scanning_) return {kBcmeNotReady, {}};
    const uint32_t scan_duration = cerf::le::U16(value.data(), kScanDurationOffset);
    if (scan_duration != 0u) Unmodeled("iscan scan duration", scan_duration);
    const bool    found       = AccessPointMatches(value);
    const int64_t duration_ns = DurationNs(value);
    auto& radio = emu_.Get<BroadcomBcm4329Radio>();
    radio.Hold();
    if (!radio.IsUp()) {
        radio.Release();
        return {BroadcomBcm4329Radio::kBcmeNotUp, {}};
    }
    found_           = found;
    scanning_        = true;
    results_pending_ = false;
    emu_.Get<ExternalDeviceClock>().Arm(*done_, duration_ns);
    LOG(Periph, "broadcom bcm4329 wl: iscan of %lld ms\n", static_cast<long long>(duration_ns / kNsPerMs));
    return {0, {}};
}

int64_t BroadcomBcm4329WlScan::DurationNs(const std::vector<uint8_t>& value) const {
    if (value[kScanTypeOffset] != kScanTypeActive) Unmodeled("iscan scan type", value[kScanTypeOffset]);
    const uint32_t requested = cerf::le::U32(value.data(), kChannelNumOffset) & kChannelCountMask;
    const uint32_t channels  = requested != 0u ? requested : kAllChannelsStub;
    const int32_t  active    = static_cast<int32_t>(cerf::le::U32(value.data(), kActiveTimeOffset));
    int64_t        dwell_ms  = active;
    if (active == kDwellDefault) {
        const bool associated = emu_.Get<BroadcomBcm4329WlJoin>().Associated();
        dwell_ms = emu_.Get<BroadcomBcm4329WlSettings>().GetWord(associated ? kWlcGetScanChannelTime
                                                                            : kWlcGetScanUnassocTime);
    } else if (active < 0) {
        Unmodeled("iscan active dwell", static_cast<uint32_t>(active));
    }
    return static_cast<int64_t>(channels) * dwell_ms * kNsPerMs;
}

bool BroadcomBcm4329WlScan::AccessPointMatches(const std::vector<uint8_t>& value) const {
    const auto& ap = emu_.Get<VirtualAccessPoint>();
    const uint32_t channel_num = cerf::le::U32(value.data(), kChannelNumOffset);
    const uint32_t channels = channel_num & kChannelCountMask;
    const uint32_t ssids = channel_num >> kSsidCountShift;
    const uint32_t ssid_list = kChannelListOffset + ((channels * 2u + 3u) & ~3u);
    if (value.size() < ssid_list + ssids * kSsidBytes) {
        Unmodeled("iscan parameters shorter than their lists", static_cast<uint32_t>(value.size()));
    }
    const int8_t bss_type = static_cast<int8_t>(value[kBssTypeOffset]);
    if (bss_type != kBssTypeIndependent && bss_type != kBssTypeInfra && bss_type != kBssTypeAny) {
        Unmodeled("iscan bss type", static_cast<uint8_t>(bss_type));
    }
    if (bss_type == kBssTypeIndependent) return false;
    const cerf::inet::MacAddress bssid = ap.Bssid();
    if (!AllBytes(value, kBssidOffset, kBssidBytes, 0xFFu) &&
        !std::equal(bssid.begin(), bssid.end(), value.begin() + kBssidOffset)) {
        return false;
    }
    bool channel_match = channels == 0u;
    for (uint32_t i = 0; i < channels; ++i) {
        const uint32_t entry = cerf::le::U16(value.data(), kChannelListOffset + i * 2u);
        if ((entry & kChanspecChannelMask) == ap.Channel()) channel_match = true;
    }
    if (!channel_match) return false;
    if (ssids == 0u) return SsidMatches(value, kScanParamsOffset);
    for (uint32_t i = 0; i < ssids; ++i) {
        if (SsidMatches(value, ssid_list + i * kSsidBytes)) return true;
    }
    return false;
}

bool BroadcomBcm4329WlScan::SsidMatches(const std::vector<uint8_t>& value, uint32_t offset) const {
    const uint32_t len = cerf::le::U32(value.data(), offset);
    if (len > kSsidMax) Unmodeled("iscan SSID length", len);
    if (len == 0u) return true;
    const std::string ssid = emu_.Get<VirtualAccessPoint>().Ssid();
    return len == ssid.size() && std::memcmp(value.data() + offset + 4u, ssid.data(), len) == 0;
}

BroadcomBcm4329WlReply BroadcomBcm4329WlScan::Results(const std::vector<uint8_t>& value) {
    if (!results_pending_) Unmodeled("iscanresults with no scan result, bytes", static_cast<uint32_t>(value.size()));
    if (value.size() < kResultsHeaderBytes) {
        Unmodeled("iscanresults request of bytes", static_cast<uint32_t>(value.size()));
    }
    const uint32_t host_buflen = cerf::le::U32(value.data(), 4u);
    std::vector<uint8_t> records;
    if (found_ && results_status_ == kStatusSuccess) records = BssInfo();
    if (kResultsFixedBytes + records.size() > host_buflen) {
        Unmodeled("iscanresults partial result, buffer", host_buflen);
    }
    std::vector<uint8_t> out(kResultsHeaderBytes, 0u);
    cerf::le::Put32(out.data(), results_status_);
    cerf::le::Put32(out.data() + 4u, kResultsFixedBytes + static_cast<uint32_t>(records.size()));
    cerf::le::Put32(out.data() + 8u, emu_.Get<BroadcomBcm4329Dongle>().BssInfoVersion());
    cerf::le::Put32(out.data() + 12u, records.empty() ? 0u : 1u);
    out.insert(out.end(), records.begin(), records.end());
    results_pending_ = false;
    return {0, out};
}

std::vector<uint8_t> BroadcomBcm4329WlScan::BssInfo() const {
    const auto& ap = emu_.Get<VirtualAccessPoint>();
    const std::vector<uint8_t> ies = ap.InformationElements();
    const std::vector<uint8_t> rates = ap.Rates();
    const std::string ssid = ap.Ssid();
    const cerf::inet::MacAddress bssid = ap.Bssid();
    const auto& dongle = emu_.Get<BroadcomBcm4329Dongle>();
    const uint32_t fixed_bytes = dongle.BssInfoBytes();
    std::vector<uint8_t> rec(fixed_bytes, 0u);
    cerf::le::Put32(rec.data(), dongle.BssInfoVersion());
    std::copy(bssid.begin(), bssid.end(), rec.begin() + 8);
    cerf::le::Put16(rec.data() + 14u, ap.BeaconPeriodTu());
    cerf::le::Put16(rec.data() + 16u, ap.Capability());
    rec[18] = static_cast<uint8_t>(ssid.size());
    std::copy(ssid.begin(), ssid.end(), rec.begin() + 19);
    const uint32_t rate_count = std::min<uint32_t>(static_cast<uint32_t>(rates.size()), kBssInfoRatesMax);
    cerf::le::Put32(rec.data() + 52u, rate_count);
    std::copy_n(rates.begin(), rate_count, rec.begin() + 56);
    cerf::le::Put16(rec.data() + 72u, static_cast<uint16_t>(ap.Channel() | kBcm4329Chanspec2G20Mhz));
    rec[76] = ap.DtimPeriod();
    cerf::le::Put16(rec.data() + 78u, static_cast<uint16_t>(ap.SignalDbm()));
    rec[80] = static_cast<uint8_t>(ap.NoiseDbm());
    cerf::le::Put16(rec.data() + 116u, static_cast<uint16_t>(fixed_bytes));
    cerf::le::Put32(rec.data() + 120u, static_cast<uint32_t>(ies.size()));
    if (fixed_bytes >= kBssInfoSnrOffset + kBssInfoSnrBytes) {
        cerf::le::Put16(rec.data() + kBssInfoSnrOffset, static_cast<uint16_t>(ap.SignalDbm() - ap.NoiseDbm()));
    }
    rec.insert(rec.end(), ies.begin(), ies.end());
    rec.resize((rec.size() + kBssInfoAlign - 1u) & ~(kBssInfoAlign - 1u), 0u);
    cerf::le::Put32(rec.data() + 4u, static_cast<uint32_t>(rec.size()));
    return rec;
}

void BroadcomBcm4329WlScan::SaveState(StateWriter& w) {
    w.Write<uint8_t>("bcm4329_scan_results_pending", results_pending_ ? 1u : 0u);
    w.Write<uint8_t>("bcm4329_scan_found", found_ ? 1u : 0u);
    w.Write<uint8_t>("bcm4329_scan_running", scanning_ ? 1u : 0u);
    w.Write<uint32_t>("bcm4329_scan_results_status", results_status_);
    emu_.Get<ExternalDeviceClock>().SaveTimer(*done_, w, "bcm4329_scan_done_");
}

void BroadcomBcm4329WlScan::RestoreState(StateReader& r) {
    uint8_t pending = 0u;
    r.Read("bcm4329_scan_results_pending", pending);
    results_pending_ = pending != 0u;
    uint8_t found = 0u;
    r.Read("bcm4329_scan_found", found);
    found_ = found != 0u;
    uint8_t running = 0u;
    r.Read("bcm4329_scan_running", running);
    scanning_ = running != 0u;
    r.Read("bcm4329_scan_results_status", results_status_);
    emu_.Get<ExternalDeviceClock>().RestoreTimer(*done_, r, "bcm4329_scan_done_");
}

void BroadcomBcm4329WlScan::Unmodeled(const char* what, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 wl: %s 0x%08X is not modeled", what, value);
}

REGISTER_SERVICE(BroadcomBcm4329WlScan);

}
