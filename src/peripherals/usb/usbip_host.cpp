#include "usbip_host.h"

#include <cerfcore/state/state_stream.h>
#include "../../platform/host_tcp_sources.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace cerfcore {

namespace {

constexpr char kUsbIpId[]          = "usbip";
constexpr char kUsbIpName[]        = "Host computer (USB/IP)";
constexpr char kTcpListen[]        = "tcp_listen";
constexpr char kTcpListenRequest[] = "usbip_tcp_listen";
constexpr char kRecommended[]      = "127.0.0.1:3240";
constexpr char kAddressInvalid[]   = "usbip_address_invalid";
constexpr char kListenFailed[]     = "usbip_listen_failed";

}

UsbIpHost::UsbIpHost(CerfEmulator& emu, std::string requested)
    : requested_(std::move(requested)), server_(std::make_shared<UsbIpServer>(emu)) {}

UsbHostType UsbIpHost::Type(CerfEmulator& emu) {
    UsbHostType type;
    type.insertable  = InsertableType{kUsbIpId, kUsbIpName, {InsertCommand{kTcpListen, {}}}};
    type.request_id  = kTcpListenRequest;
    type.recommended = kRecommended;
    type.create      = [&emu](const std::string& text) { return std::make_unique<UsbIpHost>(emu, text); };
    return type;
}

InsertedItem UsbIpHost::Item() const { return InsertedItem{kUsbIpId, kUsbIpName, UsbIpLinkFacts{server_->Address()}}; }

bool UsbIpHost::Open(UsbHostLink& link, Lost lost, UsbHostFailure& failure) {
    if (!open_.empty() && open_ == requested_) return true;
    Close();
    const std::optional<host_platform::HostPortAddress> address = host_platform::ParseHostPort(requested_);
    if (!address) {
        failure = UsbHostFailure{kAddressInvalid, 0u, requested_};
        return false;
    }
    server_->Bind(link, [lost = std::move(lost)](const std::string& where, uint32_t error) {
        lost(UsbHostFailure{kListenFailed, error, where});
    });
    uint32_t error = 0u;
    if (!server_->Start(address->host, address->port, error)) {
        failure = UsbHostFailure{kListenFailed, error, requested_};
        return false;
    }
    open_ = requested_;
    return true;
}

void UsbIpHost::Close() {
    server_->Stop();
    open_.clear();
}

void UsbIpHost::SaveState(StateWriter& w) const {
    const uint32_t bytes = static_cast<uint32_t>(requested_.size());
    w.Write("usbip_address_bytes", bytes);
    if (bytes != 0u) w.WriteBytes("usbip_address", requested_.data(), bytes);
}

void UsbIpHost::RestoreState(StateReader& r) {
    uint32_t bytes = 0u;
    r.Read("usbip_address_bytes", bytes);
    requested_.assign(bytes, '\0');
    if (bytes != 0u) r.ReadBytes("usbip_address", requested_.data(), bytes);
}

void UsbIpHost::LinkEnumerated(const UsbEnumeration& enumeration) { server_->LinkEnumerated(enumeration); }

void UsbIpHost::LinkLost() { server_->LinkLost(); }

void UsbIpHost::TransferDone(const UsbTransfer& transfer, UsbTransferStatus status) {
    server_->TransferDone(transfer, status);
}

}
