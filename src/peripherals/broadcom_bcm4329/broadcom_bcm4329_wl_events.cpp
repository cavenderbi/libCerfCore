#include "broadcom_bcm4329_wl_events.h"

#include "broadcom_bcm4329_sdpcm.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_commands.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint16_t kEtherTypeBrcm     = 0x886Cu;
constexpr uint16_t kSubtypeVendorLong = 32769u;
constexpr uint32_t kBcmLengthBase     = 0x36u + 0x2Eu;
constexpr uint8_t  kBrcmOui[3]        = {0x00u, 0x10u, 0x18u};
constexpr uint16_t kUsrSubtypeEvent   = 1u;
constexpr uint8_t  kSourceLocalBit    = 0x02u;

constexpr uint16_t kEventMsgVersion   = 1u;
constexpr uint32_t kIfnameBytes       = 16u;
constexpr uint32_t kDataPadBytes      = 2u;

}

bool BroadcomBcm4329WlEvents::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329WlEvents::Reset() {
    mask_.fill(0u);
}

std::vector<uint8_t> BroadcomBcm4329WlEvents::Mask() const {
    return std::vector<uint8_t>(mask_.begin(), mask_.end());
}

bool BroadcomBcm4329WlEvents::SetMask(const std::vector<uint8_t>& mask) {
    if (mask.size() < mask_.size()) return false;
    std::copy_n(mask.begin(), mask_.size(), mask_.begin());
    return true;
}

bool BroadcomBcm4329WlEvents::Enabled(uint32_t type) const {
    return type / 8u < mask_.size() && (mask_[type / 8u] & (1u << (type % 8u))) != 0u;
}

void BroadcomBcm4329WlEvents::Post(const BroadcomBcm4329WlEvent& event) {
    if (!Enabled(event.type)) {
        LOG(Periph, "broadcom bcm4329 wl: event %u masked\n", event.type);
        return;
    }
    const std::vector<uint8_t>& data = event.data;
    const cerf::inet::MacAddress mac = emu_.Get<BroadcomBcm4329WlCommands>().CurrentMac();
    cerf::inet::MacAddress source = mac;
    source[0] ^= kSourceLocalBit;
    std::vector<uint8_t> frame(mac.begin(), mac.end());
    frame.insert(frame.end(), source.begin(), source.end());
    cerf::be::Append16(frame, kEtherTypeBrcm);
    cerf::be::Append16(frame, kSubtypeVendorLong);
    cerf::be::Append16(frame, static_cast<uint16_t>(kBcmLengthBase + data.size()));
    frame.push_back(0u);
    frame.insert(frame.end(), std::begin(kBrcmOui), std::end(kBrcmOui));
    cerf::be::Append16(frame, kUsrSubtypeEvent);
    cerf::be::Append16(frame, kEventMsgVersion);
    cerf::be::Append16(frame, event.flags);
    cerf::be::Append32(frame, event.type);
    cerf::be::Append32(frame, event.status);
    cerf::be::Append32(frame, event.reason);
    cerf::be::Append32(frame, event.auth_type);
    cerf::be::Append32(frame, static_cast<uint32_t>(data.size()));
    frame.insert(frame.end(), event.addr.begin(), event.addr.end());
    frame.insert(frame.end(), kIfnameBytes, uint8_t{0});
    frame.insert(frame.end(), data.begin(), data.end());
    frame.insert(frame.end(), kDataPadBytes, uint8_t{0});
    LOG(Periph, "broadcom bcm4329 wl: event %u flags %u status %u reason %u auth %u, %u data bytes\n", event.type,
        event.flags, event.status, event.reason, event.auth_type, static_cast<unsigned>(data.size()));
    emu_.Get<BroadcomBcm4329Sdpcm>().QueuePacketToHost(BroadcomBcm4329Sdpcm::kEventChannel, frame, 0u);
}

void BroadcomBcm4329WlEvents::SaveState(StateWriter& w) {
    w.WriteBytes("bcm4329_wl_event_mask", mask_.data(), mask_.size());
}

void BroadcomBcm4329WlEvents::RestoreState(StateReader& r) {
    r.ReadBytes("bcm4329_wl_event_mask", mask_.data(), mask_.size());
}

REGISTER_SERVICE(BroadcomBcm4329WlEvents);

}
