#include "broadcom_bcm4329_data_path.h"

#include "broadcom_bcm4329_arp_agent.h"
#include "broadcom_bcm4329_offloads.h"
#include "broadcom_bcm4329_sdpcm.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_commands.h"
#include "broadcom_bcm4329_wl_join.h"
#include "broadcom_bcm4329_wl_settings.h"

#include "../../core/board_parts.h"
#include "../../core/deferred_jobs.h"
#include "../../net/dot11_frame.h"
#include "../../net/network_backend.h"
#include "../../net/virtual_access_point.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>

#include <algorithm>
#include <array>

namespace cerfcore {

using namespace cerf::inet;

namespace {

constexpr char     kReceiverId[]     = "bcm4329-wlan";

constexpr size_t  kTrailerChannel   = 4u;
constexpr size_t  kTrailerRssi      = 5u;
constexpr size_t  kTrailerRate      = 9u;
constexpr size_t  kTrailerMpdus     = 13u;
constexpr size_t  kTrailerHeader    = 15u;
constexpr uint8_t kSingleMpdu       = 1u;

}

bool BroadcomBcm4329DataPath::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329DataPath::OnReady() {
    receiver_id_ = kReceiverId;
    emu_.Get<NetworkBackend>().AttachReceiver(
        receiver_id_, NetworkBackend::ReceiverKind::Ethernet, [this](const uint8_t* frame, std::size_t len) {
            std::vector<uint8_t> copy(frame, frame + len);
            emu_.Get<DeferredJobs>().PostToGuestThread([this, copy = std::move(copy)] { Received(copy); });
        });
}

void BroadcomBcm4329DataPath::OnShutdown() {
    emu_.Get<NetworkBackend>().DetachReceiver(receiver_id_);
}

void BroadcomBcm4329DataPath::HostFrame(const uint8_t* frame, uint32_t bytes, uint32_t interface_index) {
    if (interface_index != 0u) Unmodeled("host data BDC interface", interface_index);
    if (bytes < kEthHeaderSize) Unmodeled("host data frame of bytes", bytes);
    emu_.Get<BroadcomBcm4329ArpAgent>().Transmit(frame, bytes);
    if (!emu_.Get<BroadcomBcm4329WlJoin>().Associated()) {
        LOG(Periph, "broadcom bcm4329 data: host frame of %u bytes discarded, not associated\n", bytes);
        return;
    }
    emu_.Get<NetworkBackend>().SendFrame(frame, bytes);
}

void BroadcomBcm4329DataPath::Received(const std::vector<uint8_t>& frame) {
    if (!emu_.Get<BroadcomBcm4329WlJoin>().Associated()) return;
    if (frame.size() < kEthHeaderSize) Unmodeled("received frame of bytes", static_cast<uint32_t>(frame.size()));
    if (!Addressed(frame.data())) return;
    std::vector<uint8_t> packet = emu_.Get<VirtualAccessPoint>().DownlinkFrame(frame);
    if (emu_.Get<BroadcomBcm4329ArpAgent>().ReceiveConsumes(packet)) return;
    const std::array<uint8_t, kTrailerBytes> trailer = Trailer(packet);
    packet.insert(packet.end(), trailer.begin(), trailer.end());
    if (!emu_.Get<BroadcomBcm4329Offloads>().Forwards(packet)) return;
    const auto rssi = static_cast<uint8_t>(static_cast<int8_t>(emu_.Get<VirtualAccessPoint>().SignalDbm()));
    emu_.Get<BroadcomBcm4329Sdpcm>().QueuePacketToHost(BroadcomBcm4329Sdpcm::kDataChannel, packet, rssi);
}

bool BroadcomBcm4329DataPath::Addressed(const uint8_t* destination) const {
    const MacAddress own = emu_.Get<BroadcomBcm4329WlCommands>().CurrentMac();
    if (std::equal(own.begin(), own.end(), destination)) return true;
    const auto& settings = emu_.Get<BroadcomBcm4329WlSettings>();
    if (settings.Promiscuous()) return true;
    if ((destination[0] & 1u) == 0u) return false;
    if (std::all_of(destination, destination + kEthMacSize, [](uint8_t b) { return b == 0xFFu; })) return true;
    return settings.MulticastAccepted(destination);
}

std::array<uint8_t, BroadcomBcm4329DataPath::kTrailerBytes> BroadcomBcm4329DataPath::Trailer(const std::vector<uint8_t>& mpdu) const {
    auto& ap = emu_.Get<VirtualAccessPoint>();
    auto& commands = emu_.Get<BroadcomBcm4329WlCommands>();
    std::array<uint8_t, kTrailerBytes> trailer{};
    cerf::le::Put32(trailer.data(), commands.PhyType());
    trailer[kTrailerChannel] = ap.Channel();
    cerf::le::Put32(trailer.data() + kTrailerRssi, static_cast<uint32_t>(static_cast<int32_t>(ap.SignalDbm())));
    cerf::le::Put32(trailer.data() + kTrailerRate, commands.LinkRate());
    trailer[kTrailerMpdus] = kSingleMpdu;
    std::copy(mpdu.begin(), mpdu.begin() + kDot11DataHeaderSize, trailer.begin() + kTrailerHeader);
    return trailer;
}

void BroadcomBcm4329DataPath::SaveState(StateWriter& w) {
    emu_.Get<VirtualAccessPoint>().SaveState(w);
}

void BroadcomBcm4329DataPath::RestoreState(StateReader& r) {
    emu_.Get<VirtualAccessPoint>().RestoreState(r);
}

void BroadcomBcm4329DataPath::Unmodeled(const char* what, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 data: %s 0x%08X is not modeled", what, value);
}

REGISTER_SERVICE(BroadcomBcm4329DataPath);

}
