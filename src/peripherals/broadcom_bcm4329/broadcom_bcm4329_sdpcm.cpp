#include "broadcom_bcm4329_sdpcm.h"

#include "broadcom_bcm4329_data_path.h"
#include "broadcom_bcm4329_dongle.h"
#include "broadcom_bcm4329_sdio_device.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_commands.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint32_t kHeaderBytes      = 12u;
constexpr uint32_t kSeqOffset        = 4u;
constexpr uint32_t kChannelOffset    = 5u;
constexpr uint32_t kDataOffsetOffset = 7u;
constexpr uint32_t kWindowOffset     = 9u;
constexpr uint8_t  kChannelMask      = 0x0Fu;
constexpr uint8_t  kFlagsMask        = 0xF0u;
constexpr uint8_t  kReceivePostCount       = 8u;
constexpr uint8_t  kCreditMargin     = 2u;

constexpr uint32_t kHostMailboxFrameInd = 1u << 2;

constexpr uint32_t kBdcHeaderBytes   = 4u;
constexpr uint32_t kBdcVersionShift  = 4u;
constexpr uint8_t  kBdcInterfaceMask = 0x0Fu;
constexpr uint8_t  kBdcVersionRssi   = 1u;

constexpr char kTxGlom[]      = "bus:txglom";
constexpr char kTxGlomAlign[] = "bus:txglomalign";

}

bool BroadcomBcm4329Sdpcm::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329Sdpcm::HostBytes(const uint8_t* data, uint32_t bytes) {
    host_frame_.insert(host_frame_.end(), data, data + bytes);
}

void BroadcomBcm4329Sdpcm::HostFrameDone() {
    std::vector<uint8_t> frame;
    frame.swap(host_frame_);
    if (frame.size() < kHeaderBytes) Unmodeled("host frame shorter than its header", frame.size());
    const uint32_t len   = cerf::le::U16(frame.data(), 0u);
    const uint32_t check = cerf::le::U16(frame.data(), 2u);
    if (((len ^ check) & 0xFFFFu) != 0xFFFFu) Unmodeled("host frame tag", len | (check << 16));
    if (len < kHeaderBytes || len > frame.size()) Unmodeled("host frame length", len);
    const uint8_t flags = frame[kChannelOffset] & kFlagsMask;
    if (flags != 0u) Unmodeled("host frame flags", flags);
    const uint32_t doff = frame[kDataOffsetOffset];
    if (doff < kHeaderBytes || doff > len) Unmodeled("host frame data offset", doff);
    next_host_seq_ = static_cast<uint8_t>(frame[kSeqOffset] + 1u);
    Dispatch(frame[kChannelOffset] & kChannelMask, frame.data() + doff, len - doff);
    const auto limit = static_cast<uint8_t>(next_host_seq_ + kReceivePostCount);
    const auto left  = static_cast<uint8_t>(advertised_window_ - next_host_seq_);
    if (limit != advertised_window_ && left <= kCreditMargin) SendCredit();
}

void BroadcomBcm4329Sdpcm::SendCredit() {
    QueueToHost(kEventChannel, {});
}

void BroadcomBcm4329Sdpcm::Dispatch(uint32_t channel, const uint8_t* payload, uint32_t bytes) {
    if (channel == kControlChannel) {
        in_control_ = true;
        const std::vector<uint8_t> response = emu_.Get<BroadcomBcm4329WlCommands>().Control(payload, bytes);
        in_control_ = false;
        QueueToHost(kControlChannel, response);
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> deferred;
        deferred.swap(deferred_);
        for (const auto& [deferred_channel, deferred_payload] : deferred) {
            QueueToHost(deferred_channel, deferred_payload);
        }
        return;
    }
    if (channel == kDataChannel) {
        const uint8_t version = emu_.Get<BroadcomBcm4329Dongle>().BdcVersion();
        if (bytes < kBdcHeaderBytes || (payload[0] >> kBdcVersionShift) != version) {
            LOG(Periph, "broadcom bcm4329 sdpcm: host data frame of %u bytes dropped, BDC flags 0x%02X\n", bytes,
                bytes != 0u ? payload[0] : 0u);
            return;
        }
        emu_.Get<BroadcomBcm4329DataPath>().HostFrame(payload + kBdcHeaderBytes, bytes - kBdcHeaderBytes,
                                                      payload[2] & kBdcInterfaceMask);
        return;
    }
    Unmodeled("host frame on channel", channel);
}

void BroadcomBcm4329Sdpcm::QueueToHost(uint32_t channel, const std::vector<uint8_t>& payload) {
    if (in_control_ && channel != kControlChannel) {
        deferred_.emplace_back(channel, payload);
        return;
    }
    std::vector<uint8_t> frame(kHeaderBytes, 0u);
    const uint32_t len = kHeaderBytes + static_cast<uint32_t>(payload.size());
    cerf::le::Put16(frame.data(), static_cast<uint16_t>(len));
    cerf::le::Put16(frame.data() + 2u, static_cast<uint16_t>(~len));
    frame[kSeqOffset]        = device_seq_++;
    frame[kChannelOffset]    = static_cast<uint8_t>(channel);
    frame[kDataOffsetOffset] = static_cast<uint8_t>(kHeaderBytes);
    advertised_window_       = static_cast<uint8_t>(next_host_seq_ + kReceivePostCount);
    frame[kWindowOffset]     = advertised_window_;
    frame.insert(frame.end(), payload.begin(), payload.end());
    to_host_.push_back(std::move(frame));
    emu_.Get<BroadcomBcm4329SdioDevice>().RaiseToHost(kHostMailboxFrameInd);
}

void BroadcomBcm4329Sdpcm::QueuePacketToHost(uint32_t channel, const std::vector<uint8_t>& packet, uint8_t rssi) {
    const uint8_t version = emu_.Get<BroadcomBcm4329Dongle>().BdcVersion();
    std::vector<uint8_t> payload = {static_cast<uint8_t>(version << kBdcVersionShift), 0u, 0u,
                                    version == kBdcVersionRssi ? rssi : uint8_t{0}};
    payload.insert(payload.end(), packet.begin(), packet.end());
    QueueToHost(channel, payload);
}

void BroadcomBcm4329Sdpcm::ReadBytes(uint8_t* out, uint32_t bytes) {
    std::fill(out, out + bytes, uint8_t{0});
    if (to_host_.empty()) return;
    const std::vector<uint8_t>& frame = to_host_.front();
    if (read_cursor_ < frame.size()) {
        const uint32_t n = std::min<uint32_t>(bytes, static_cast<uint32_t>(frame.size()) - read_cursor_);
        std::copy(frame.begin() + read_cursor_, frame.begin() + read_cursor_ + n, out);
    }
    read_cursor_ += bytes;
}

void BroadcomBcm4329Sdpcm::ReadDone() {
    if (to_host_.empty() || read_cursor_ < to_host_.front().size()) return;
    to_host_.pop_front();
    read_cursor_ = 0u;
}

bool BroadcomBcm4329Sdpcm::HandlesBusIovar(const std::string& iovar) const {
    return iovar == kTxGlom || iovar == kTxGlomAlign;
}

void BroadcomBcm4329Sdpcm::SetBusIovar(const std::string& iovar, const std::vector<uint8_t>& value) {
    if (value.size() < 4u) Unmodeled("bus iovar value bytes", static_cast<uint32_t>(value.size()));
    const uint32_t word = cerf::le::U32(value.data(), 0u);
    if (iovar == kTxGlomAlign) {
        tx_glom_align_ = word;
        return;
    }
    if (iovar == kTxGlom && word == 0u) return;
    Unmodeled("bus:txglom value", word);
}

void BroadcomBcm4329Sdpcm::Reset() {
    host_frame_.clear();
    to_host_.clear();
    deferred_.clear();
    in_control_    = false;
    read_cursor_   = 0u;
    device_seq_    = 0u;
    next_host_seq_ = 0u;
    advertised_window_ = 0u;
    tx_glom_align_ = 0u;
}

void BroadcomBcm4329Sdpcm::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_sdpcm_host_frame_bytes", static_cast<uint32_t>(host_frame_.size()));
    w.WriteBytes("bcm4329_sdpcm_host_frame", host_frame_.data(), host_frame_.size());
    w.Write<uint32_t>("bcm4329_sdpcm_queued", static_cast<uint32_t>(to_host_.size()));
    for (const auto& frame : to_host_) {
        w.Write<uint32_t>("bcm4329_sdpcm_frame_bytes", static_cast<uint32_t>(frame.size()));
        w.WriteBytes("bcm4329_sdpcm_frame", frame.data(), frame.size());
    }
    w.Write<uint32_t>("bcm4329_sdpcm_read_cursor", read_cursor_);
    w.Write<uint8_t>("bcm4329_sdpcm_device_seq", device_seq_);
    w.Write<uint8_t>("bcm4329_sdpcm_next_host_seq", next_host_seq_);
    w.Write<uint8_t>("bcm4329_sdpcm_advertised_window", advertised_window_);
    w.Write<uint32_t>("bcm4329_sdpcm_tx_glom_align", tx_glom_align_);
}

void BroadcomBcm4329Sdpcm::RestoreState(StateReader& r) {
    uint32_t bytes = 0u;
    r.Read("bcm4329_sdpcm_host_frame_bytes", bytes);
    host_frame_.resize(bytes);
    r.ReadBytes("bcm4329_sdpcm_host_frame", host_frame_.data(), host_frame_.size());
    uint32_t queued = 0u;
    r.Read("bcm4329_sdpcm_queued", queued);
    to_host_.assign(queued, {});
    for (auto& frame : to_host_) {
        r.Read("bcm4329_sdpcm_frame_bytes", bytes);
        frame.resize(bytes);
        r.ReadBytes("bcm4329_sdpcm_frame", frame.data(), frame.size());
    }
    r.Read("bcm4329_sdpcm_read_cursor", read_cursor_);
    r.Read("bcm4329_sdpcm_device_seq", device_seq_);
    r.Read("bcm4329_sdpcm_next_host_seq", next_host_seq_);
    r.Read("bcm4329_sdpcm_advertised_window", advertised_window_);
    r.Read("bcm4329_sdpcm_tx_glom_align", tx_glom_align_);
}

void BroadcomBcm4329Sdpcm::Unmodeled(const char* what, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 sdpcm: %s 0x%08X is not modeled", what, value);
}

REGISTER_SERVICE(BroadcomBcm4329Sdpcm);

}
