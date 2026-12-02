#include "usb_host_transfers.h"

#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint8_t kSetupStage  = 0u;
constexpr uint8_t kDataStage   = 1u;
constexpr uint8_t kStatusStage = 2u;

constexpr uint8_t kZeroPacketSent = 1u;

}

UsbTransferStatus UsbHostTransfers::Failure(UsbHandshake handshake) {
    switch (handshake) {
    case UsbHandshake::kStall:      return UsbTransferStatus::kStall;
    case UsbHandshake::kNoResponse: return UsbTransferStatus::kNoResponse;
    case UsbHandshake::kBabble:     return UsbTransferStatus::kBabble;
    default:                        return UsbTransferStatus::kPending;
    }
}

UsbTransferStatus UsbHostTransfers::Advance(UsbTransfer& t) {
    if (t.control) return Control(t);
    const uint32_t length = static_cast<uint32_t>(t.data.size());
    return t.in ? ReadPackets(t, length) : WritePackets(t, length);
}

UsbTransferStatus UsbHostTransfers::ReadPackets(UsbTransfer& t, uint32_t length) {
    const uint32_t mps = port_.MaxPacket(t.ep, true);
    if (mps == 0u) return UsbTransferStatus::kNoResponse;
    while (t.actual < length) {
        uint32_t           got       = 0u;
        const UsbHandshake handshake = port_.In(t.ep, t.data.data() + t.actual, length - t.actual, got);
        if (handshake != UsbHandshake::kAck) return Failure(handshake);
        t.actual += got;
        if (got < mps) break;
    }
    return UsbTransferStatus::kDone;
}

UsbTransferStatus UsbHostTransfers::WritePackets(UsbTransfer& t, uint32_t length) {
    const uint32_t mps = port_.MaxPacket(t.ep, false);
    if (mps == 0u) return UsbTransferStatus::kNoResponse;
    while (t.actual < length) {
        const uint32_t     n         = std::min(mps, length - t.actual);
        const UsbHandshake handshake = port_.Out(t.ep, t.data.data() + t.actual, n);
        if (handshake != UsbHandshake::kAck) return Failure(handshake);
        t.actual += n;
        if (n < mps) return UsbTransferStatus::kDone;
    }
    const bool zero_packet = !t.control && (length == 0u || (t.zero_packet && length % mps == 0u));
    if (zero_packet && t.stage != kZeroPacketSent) {
        const UsbHandshake handshake = port_.Out(t.ep, nullptr, 0u);
        if (handshake != UsbHandshake::kAck) return Failure(handshake);
        t.stage = kZeroPacketSent;
    }
    return UsbTransferStatus::kDone;
}

UsbTransferStatus UsbHostTransfers::StatusStage(UsbTransfer& t, bool data_in) {
    uint32_t           got       = 0u;
    const UsbHandshake handshake = data_in ? port_.Out(t.ep, nullptr, 0u) : port_.In(t.ep, nullptr, 0u, got);
    if (handshake != UsbHandshake::kAck) return Failure(handshake);
    return UsbTransferStatus::kDone;
}

UsbTransferStatus UsbHostTransfers::Control(UsbTransfer& t) {
    const UsbDevice::SetupPacket request = UsbDevice::SetupPacket::Decode(t.setup);
    const bool     data_in = (request.bmRequestType & UsbDevice::kReqDirDeviceToHost) != 0u;
    const uint32_t length  = std::min<uint32_t>(request.wLength, static_cast<uint32_t>(t.data.size()));
    if (t.stage == kSetupStage) {
        const UsbHandshake handshake = port_.Setup(t.ep, t.setup);
        if (handshake != UsbHandshake::kAck) return Failure(handshake);
        t.actual = 0u;
        t.stage  = length != 0u ? kDataStage : kStatusStage;
    }
    if (t.stage == kDataStage) {
        const UsbTransferStatus status = data_in ? ReadPackets(t, length) : WritePackets(t, length);
        if (status != UsbTransferStatus::kDone) return status;
        t.stage = kStatusStage;
    }
    return StatusStage(t, data_in && length != 0u);
}

void UsbTransfer::SaveState(StateWriter& w) const {
    w.Write("usblink_tag", tag);
    w.Write("usblink_ep", ep);
    w.Write<uint8_t>("usblink_in", in ? 1u : 0u);
    w.Write<uint8_t>("usblink_control", control ? 1u : 0u);
    w.Write<uint8_t>("usblink_zero_packet", zero_packet ? 1u : 0u);
    w.WriteBytes("usblink_setup", setup, sizeof(setup));
    const uint32_t bytes = static_cast<uint32_t>(data.size());
    w.Write("usblink_data_bytes", bytes);
    if (bytes != 0u) w.WriteBytes("usblink_data", data.data(), bytes);
    w.Write("usblink_actual", actual);
    w.Write("usblink_stage", stage);
}

void UsbTransfer::RestoreState(StateReader& r) {
    uint8_t flag = 0u;
    r.Read("usblink_tag", tag);
    r.Read("usblink_ep", ep);
    r.Read("usblink_in", flag);
    in = flag != 0u;
    r.Read("usblink_control", flag);
    control = flag != 0u;
    r.Read("usblink_zero_packet", flag);
    zero_packet = flag != 0u;
    r.ReadBytes("usblink_setup", setup, sizeof(setup));
    uint32_t bytes = 0u;
    r.Read("usblink_data_bytes", bytes);
    data.assign(bytes, 0u);
    if (bytes != 0u) r.ReadBytes("usblink_data", data.data(), bytes);
    r.Read("usblink_actual", actual);
    r.Read("usblink_stage", stage);
}

}
