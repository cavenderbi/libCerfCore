#include "virtual_access_point.h"

#include "dot11_frame.h"
#include "../execution/guest_cycle_clock.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <iterator>

namespace cerfcore {

namespace {

constexpr char     kSsid[]           = "CERF";
constexpr uint8_t  kBssid[]          = {0x02, 0x00, 0x43, 0x45, 0x52, 0x46};
constexpr uint8_t  kChannel          = 6u;
constexpr uint16_t kBeaconPeriodTu   = 100u;
constexpr uint8_t  kDtimPeriod       = 1u;
constexpr uint16_t kCapabilityEss    = 0x0001u;
constexpr int16_t  kSignalDbm        = -50;
constexpr int8_t   kNoiseDbm         = -92;

constexpr uint8_t kBasicRate         = 0x80u;
constexpr uint8_t kRates[] = {
    kBasicRate | 0x02u, kBasicRate | 0x04u, kBasicRate | 0x0Bu, kBasicRate | 0x16u,
    0x0Cu, 0x12u, 0x18u, 0x24u, 0x30u, 0x48u, 0x60u, 0x6Cu,
};
constexpr size_t kSupportedRatesMax  = 8u;

constexpr uint16_t kAssociationId          = 1u;
constexpr uint16_t kAssociationIdFieldBits = 0xC000u;
constexpr int64_t  kNsPerUs                = 1000;

constexpr uint16_t kFrameTypeData       = 2u;
constexpr uint16_t kFrameTypeShift      = 2u;
constexpr uint16_t kFrameControlData    = kFrameTypeData << kFrameTypeShift;
constexpr uint16_t kFrameControlFromDs  = 0x0200u;
constexpr uint16_t kDurationStub        = 0u;
constexpr uint16_t kSequenceShift       = 4u;
constexpr uint16_t kSequenceModulus     = 0x1000u;

constexpr uint8_t kElementSsid       = 0u;
constexpr uint8_t kElementRates      = 1u;
constexpr uint8_t kElementDsParams   = 3u;
constexpr uint8_t kElementExtRates   = 50u;

void AppendElement(std::vector<uint8_t>& out, uint8_t id, const uint8_t* body, size_t bytes) {
    out.push_back(id);
    out.push_back(static_cast<uint8_t>(bytes));
    out.insert(out.end(), body, body + bytes);
}

}

std::string VirtualAccessPoint::Ssid() const {
    return kSsid;
}

cerf::inet::MacAddress VirtualAccessPoint::Bssid() const {
    cerf::inet::MacAddress mac{};
    std::copy(std::begin(kBssid), std::end(kBssid), mac.begin());
    return mac;
}

uint8_t VirtualAccessPoint::Channel() const {
    return kChannel;
}

uint16_t VirtualAccessPoint::BeaconPeriodTu() const {
    return kBeaconPeriodTu;
}

uint8_t VirtualAccessPoint::DtimPeriod() const {
    return kDtimPeriod;
}

uint16_t VirtualAccessPoint::Capability() const {
    return kCapabilityEss;
}

std::vector<uint8_t> VirtualAccessPoint::Rates() const {
    return std::vector<uint8_t>(std::begin(kRates), std::end(kRates));
}

int16_t VirtualAccessPoint::SignalDbm() const {
    return kSignalDbm;
}

int8_t VirtualAccessPoint::NoiseDbm() const {
    return kNoiseDbm;
}

std::vector<uint8_t> VirtualAccessPoint::InformationElements() const {
    std::vector<uint8_t> out = SsidElement(Ssid());
    const std::vector<uint8_t> rates = Rates();
    const std::vector<uint8_t> supported = SupportedRatesElement(rates);
    out.insert(out.end(), supported.begin(), supported.end());
    AppendElement(out, kElementDsParams, &kChannel, 1u);
    const std::vector<uint8_t> extended = ExtendedRatesElement(rates);
    out.insert(out.end(), extended.begin(), extended.end());
    return out;
}

std::vector<uint8_t> VirtualAccessPoint::AssociationResponseElements() const {
    const std::vector<uint8_t> rates = Rates();
    std::vector<uint8_t> out = SupportedRatesElement(rates);
    const std::vector<uint8_t> extended = ExtendedRatesElement(rates);
    out.insert(out.end(), extended.begin(), extended.end());
    return out;
}

uint16_t VirtualAccessPoint::AssociationId() const {
    return kAssociationId | kAssociationIdFieldBits;
}

uint64_t VirtualAccessPoint::TimestampUs() const {
    return static_cast<uint64_t>(emu_.Get<GuestCycleClock>().NowNs() / kNsPerUs);
}

std::vector<uint8_t> VirtualAccessPoint::DownlinkFrame(const std::vector<uint8_t>& ethernet) {
    const cerf::inet::MacAddress bssid = Bssid();
    std::vector<uint8_t> out;
    cerf::le::Append16(out, kFrameControlData | kFrameControlFromDs);
    cerf::le::Append16(out, kDurationStub);
    out.insert(out.end(), ethernet.begin() + cerf::inet::kEthOffDst,
               ethernet.begin() + cerf::inet::kEthOffDst + cerf::inet::kEthMacSize);
    out.insert(out.end(), bssid.begin(), bssid.end());
    out.insert(out.end(), ethernet.begin() + cerf::inet::kEthOffSrc,
               ethernet.begin() + cerf::inet::kEthOffSrc + cerf::inet::kEthMacSize);
    cerf::le::Append16(out, static_cast<uint16_t>(sequence_ << kSequenceShift));
    sequence_ = static_cast<uint16_t>((sequence_ + 1u) % kSequenceModulus);
    out.insert(out.end(), std::begin(cerf::inet::kRfc1042Header), std::end(cerf::inet::kRfc1042Header));
    out.insert(out.end(), ethernet.begin() + cerf::inet::kEthOffType, ethernet.end());
    return out;
}

void VirtualAccessPoint::SaveState(StateWriter& w) {
    w.Write<uint16_t>("virtual_ap_sequence", sequence_);
}

void VirtualAccessPoint::RestoreState(StateReader& r) {
    r.Read("virtual_ap_sequence", sequence_);
}

std::vector<uint8_t> VirtualAccessPoint::SsidElement(const std::string& ssid) const {
    std::vector<uint8_t> out;
    AppendElement(out, kElementSsid, reinterpret_cast<const uint8_t*>(ssid.data()), ssid.size());
    return out;
}

std::vector<uint8_t> VirtualAccessPoint::SupportedRatesElement(const std::vector<uint8_t>& rates) const {
    std::vector<uint8_t> out;
    AppendElement(out, kElementRates, rates.data(), std::min(rates.size(), kSupportedRatesMax));
    return out;
}

std::vector<uint8_t> VirtualAccessPoint::ExtendedRatesElement(const std::vector<uint8_t>& rates) const {
    std::vector<uint8_t> out;
    if (rates.size() > kSupportedRatesMax) {
        AppendElement(out, kElementExtRates, rates.data() + kSupportedRatesMax, rates.size() - kSupportedRatesMax);
    }
    return out;
}

REGISTER_SERVICE(VirtualAccessPoint);

}
