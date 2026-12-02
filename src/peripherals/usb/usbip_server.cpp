#include "usbip_server.h"

#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/instance_threads.h>
#include <cerfcore/core/log.h>
#include "../../core/deferred_jobs.h"
#include "../../platform/host_tcp_sources.h"

#include <cstring>
#include <new>
#include <utility>

namespace cerfcore {

namespace {

using cerf::be::Append16;
using cerf::be::Append32;
using cerf::be::U16;
using cerf::be::U32;

constexpr uint16_t kUsbIpVersion   = 0x0111u;
constexpr uint16_t kOpReqDevList   = 0x8005u;
constexpr uint16_t kOpRepDevList   = 0x0005u;
constexpr uint16_t kOpReqImport    = 0x8003u;
constexpr uint16_t kOpRepImport    = 0x0003u;
constexpr uint32_t kCmdSubmit      = 1u;
constexpr uint32_t kCmdUnlink      = 2u;
constexpr uint32_t kRetSubmit      = 3u;
constexpr uint32_t kRetUnlink      = 4u;
constexpr uint32_t kDirectionIn    = 1u;
constexpr uint32_t kOpHeaderBytes  = 8u;
constexpr uint32_t kBusIdBytes     = 32u;
constexpr uint32_t kPathBytes      = 256u;
constexpr uint32_t kCmdHeaderBytes = 48u;
constexpr uint32_t kNotIsochronous = 0xFFFFFFFFu;
constexpr uint32_t kUrbZeroPacket  = 0x40u;
constexpr uint32_t kBusNumber      = 1u;
constexpr uint32_t kDeviceNumber   = 1u;
constexpr uint32_t kSpeedFull      = 2u;
constexpr uint32_t kSpeedHigh      = 3u;
constexpr char     kBusId[]        = "1-1";

constexpr uint32_t kOffSeqnum       = 4u;
constexpr uint32_t kOffDirection    = 12u;
constexpr uint32_t kOffEndpoint     = 16u;
constexpr uint32_t kOffFlags        = 20u;
constexpr uint32_t kOffVictim       = 20u;
constexpr uint32_t kOffLength       = 24u;
constexpr uint32_t kOffSetup        = 40u;
constexpr uint32_t kMaxEndpoint     = 15u;
constexpr uint32_t kOffOpCode       = 2u;
constexpr uint32_t kCfgOffInterfaces = 4u;
constexpr uint32_t kCfgOffValue      = 5u;
constexpr uint32_t kDevOffClass      = 4u;
constexpr uint32_t kDevOffSubClass   = 5u;
constexpr uint32_t kDevOffProtocol   = 6u;
constexpr uint32_t kDevOffConfigs    = 17u;

constexpr int32_t kStatusOk         = 0;
constexpr int32_t kStatusStall      = -32;
constexpr int32_t kStatusNoResponse = -71;
constexpr int32_t kStatusBabble     = -75;
constexpr int32_t kStatusUnlinked   = -104;

constexpr uint32_t kAcceptPollMs = 200u;
constexpr uint32_t kReadPollMs   = 20u;
constexpr uint32_t kWriteWaitMs  = 1000u;

int32_t StatusOf(UsbTransferStatus status) {
    switch (status) {
    case UsbTransferStatus::kStall:      return kStatusStall;
    case UsbTransferStatus::kBabble:     return kStatusBabble;
    case UsbTransferStatus::kNoResponse: return kStatusNoResponse;
    default:                             return kStatusOk;
    }
}

}

UsbIpServer::UsbIpServer(CerfEmulator& emu) : emu_(emu) {}

UsbIpServer::~UsbIpServer() { Stop(); }

void UsbIpServer::Bind(UsbHostLink& link, ListenerFailed failed) {
    link_   = &link;
    failed_ = std::move(failed);
}

bool UsbIpServer::Start(const std::string& host, uint16_t port, uint32_t& error) {
    jobs_ = &emu_.Get<DeferredJobs>();
    std::unique_ptr<host_platform::HostStreamSource> listener = host_platform::NewTcpListener(host, port);
    if (!listener->Start(error)) return false;
    {
        std::lock_guard<std::mutex> lk(listener_mtx_);
        listener_ = std::move(listener);
    }
    stop_ = false;
    ++client_;
    thread_ = emu_.Get<InstanceThreads>().Start([this] { Serve(); });
    return true;
}

void UsbIpServer::Stop() {
    stop_ = true;
    ++client_;
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> lk(listener_mtx_);
    listener_.reset();
}

std::string UsbIpServer::Address() const {
    std::lock_guard<std::mutex> lk(listener_mtx_);
    return listener_ ? listener_->Address() : std::string();
}

void UsbIpServer::LinkEnumerated(const UsbEnumeration& enumeration) {
    std::lock_guard<std::mutex> lk(mtx_);
    enumeration_ = enumeration;
    ready_       = true;
}

void UsbIpServer::LinkLost() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        ready_ = false;
        replies_.clear();
    }
    outstanding_.clear();
    active_ = 0u;
    ++client_;
}

void UsbIpServer::TransferDone(const UsbTransfer& transfer, UsbTransferStatus status) {
    if (outstanding_.erase(transfer.tag) == 0u) return;
    const bool in = transfer.control ? (UsbDevice::SetupPacket::Decode(transfer.setup).bmRequestType &
                                        UsbDevice::kReqDirDeviceToHost) != 0u
                                     : transfer.in;
    const uint32_t actual = status == UsbTransferStatus::kDone ? transfer.actual : 0u;
    std::vector<uint8_t> reply;
    Append32(reply, kRetSubmit);
    Append32(reply, transfer.tag);
    Append32(reply, 0u);
    Append32(reply, 0u);
    Append32(reply, 0u);
    Append32(reply, static_cast<uint32_t>(StatusOf(status)));
    Append32(reply, actual);
    Append32(reply, 0u);
    Append32(reply, kNotIsochronous);
    Append32(reply, 0u);
    reply.resize(kCmdHeaderBytes, 0u);
    if (in) reply.insert(reply.end(), transfer.data.begin(), transfer.data.begin() + actual);
    QueueReply(active_, std::move(reply));
}

void UsbIpServer::Submit(uint64_t client, UsbTransfer transfer) {
    if (client != client_.load()) return;
    const std::optional<uint8_t> type = link_->EndpointType(transfer.ep, transfer.in);
    if (!type) {
        LOG(UsbOtg, "[USBIP] CMD_SUBMIT %u to endpoint %u %s has no pipe\n", transfer.tag, transfer.ep,
            transfer.in ? "IN" : "OUT");
        return;
    }
    if (*type == UsbDevice::kEpAttrIsochronous) {
        emu_.Get<Fatal>().Die("USB/IP: isochronous transfer to endpoint %u is not modeled", transfer.ep);
    }
    transfer.control = *type == UsbDevice::kEpAttrControl;
    if (active_ != client) {
        DropOutstanding();
        active_ = client;
    }
    outstanding_.insert(transfer.tag);
    link_->Submit(std::move(transfer));
}

void UsbIpServer::DropOutstanding() {
    for (const uint32_t tag : outstanding_) link_->Unlink(tag);
    outstanding_.clear();
}

void UsbIpServer::Unlink(uint64_t client, uint32_t seqnum, uint32_t victim) {
    if (client != client_.load()) return;
    const bool found = outstanding_.erase(victim) != 0u && link_->Unlink(victim);
    LOG(UsbOtg, "[USBIP] CMD_UNLINK %u of %u: %s\n", seqnum, victim, found ? "unlinked" : "not pending");
    std::vector<uint8_t> reply;
    Append32(reply, kRetUnlink);
    Append32(reply, seqnum);
    Append32(reply, 0u);
    Append32(reply, 0u);
    Append32(reply, 0u);
    Append32(reply, static_cast<uint32_t>(found ? kStatusUnlinked : kStatusOk));
    reply.resize(kCmdHeaderBytes, 0u);
    QueueReply(client, std::move(reply));
}

void UsbIpServer::EndClient(uint64_t client) {
    if (active_ == client) {
        if (stop_) outstanding_.clear();
        else       DropOutstanding();
        active_ = 0u;
    }
    if (!stop_) link_->ResetDevice();
}

void UsbIpServer::QueueReply(uint64_t client, std::vector<uint8_t> bytes) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (client != client_.load()) return;
    replies_.push_back(std::move(bytes));
}

void UsbIpServer::Serve() {
    while (!stop_) {
        std::unique_ptr<host_platform::HostStream> peer;
        uint32_t                                   error = 0u;
        const host_platform::StreamWait wait = listener_->AcceptPeer(kAcceptPollMs, peer, error);
        if (wait == host_platform::StreamWait::kFailed) {
            LOG(UsbOtg, "[USBIP] listener on %s failed with error %u\n", listener_->Address().c_str(), error);
            failed_(listener_->Address(), error);
            return;
        }
        if (wait != host_platform::StreamWait::kReady || !peer) continue;
        LOG(UsbOtg, "[USBIP] client %s connected\n", peer->PeerName().c_str());
        ServePeer(*peer);
        peer->Shutdown();
        LOG(UsbOtg, "[USBIP] client %s disconnected\n", peer->PeerName().c_str());
    }
}

bool UsbIpServer::ReadExact(host_platform::HostStream& peer, uint8_t* dst, uint32_t size) {
    uint32_t done = 0u;
    while (done < size && !stop_) {
        uint32_t                        error = 0u;
        const host_platform::StreamWait wait  = peer.WaitReadable(kReadPollMs, error);
        if (wait == host_platform::StreamWait::kTimeout) continue;
        if (wait != host_platform::StreamWait::kReady) return false;
        uint32_t got = 0u;
        if (peer.Read(dst + done, size - done, got, error) != host_platform::StreamIo::kDone || got == 0u) return false;
        done += got;
    }
    return done == size;
}

bool UsbIpServer::WriteAll(host_platform::HostStream& peer, const std::vector<uint8_t>& bytes) {
    uint32_t done = 0u;
    while (done < bytes.size()) {
        uint32_t       wrote = 0u;
        uint32_t       error = 0u;
        const uint32_t left  = static_cast<uint32_t>(bytes.size()) - done;
        if (peer.Write(bytes.data() + done, left, kWriteWaitMs, wrote, error) != host_platform::StreamIo::kDone) {
            return false;
        }
        done += wrote;
    }
    return true;
}

void UsbIpServer::ServePeer(host_platform::HostStream& peer) {
    uint8_t header[kOpHeaderBytes] = {};
    if (!ReadExact(peer, header, kOpHeaderBytes)) return;
    const uint16_t code = U16(header, kOffOpCode);
    if (code == kOpReqDevList) {
        AnswerDeviceList(peer);
        return;
    }
    if (code != kOpReqImport) {
        LOG(UsbOtg, "[USBIP] client sent operation 0x%04X\n", code);
        return;
    }
    uint8_t busid[kBusIdBytes] = {};
    if (!ReadExact(peer, busid, kBusIdBytes)) return;
    if (AnswerImport(peer, busid)) ServeUrbs(peer);
}

std::vector<uint8_t> UsbIpServer::DeviceRecord() const {
    const std::vector<uint8_t>& dev = enumeration_.device;
    const std::vector<uint8_t>& cfg = enumeration_.configuration;
    std::vector<uint8_t>        record(kPathBytes + kBusIdBytes, 0u);
    std::memcpy(record.data(), kBusId, sizeof(kBusId));
    std::memcpy(record.data() + kPathBytes, kBusId, sizeof(kBusId));
    Append32(record, kBusNumber);
    Append32(record, kDeviceNumber);
    Append32(record, enumeration_.high_speed ? kSpeedHigh : kSpeedFull);
    Append16(record, cerf::le::U16(dev.data(), UsbDevice::kDevDescOffIdVendor));
    Append16(record, cerf::le::U16(dev.data(), UsbDevice::kDevDescOffIdProduct));
    Append16(record, cerf::le::U16(dev.data(), UsbDevice::kDevDescOffBcdDevice));
    record.push_back(dev[kDevOffClass]);
    record.push_back(dev[kDevOffSubClass]);
    record.push_back(dev[kDevOffProtocol]);
    record.push_back(cfg[kCfgOffValue]);
    record.push_back(dev[kDevOffConfigs]);
    record.push_back(cfg[kCfgOffInterfaces]);
    return record;
}

bool UsbIpServer::AnswerDeviceList(host_platform::HostStream& peer) {
    std::vector<uint8_t> reply;
    Append16(reply, kUsbIpVersion);
    Append16(reply, kOpRepDevList);
    Append32(reply, 0u);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        Append32(reply, ready_ ? 1u : 0u);
        if (ready_) {
            const std::vector<uint8_t> record = DeviceRecord();
            reply.insert(reply.end(), record.begin(), record.end());
            UsbDevice::ForEachDescriptor(enumeration_.configuration, [&reply](const uint8_t* d, uint32_t length) {
                if (d[UsbDevice::kDescOffType] != UsbDevice::kDescInterface || length < UsbDevice::kIfDescSize) return;
                if (d[UsbDevice::kIfDescOffAlternate] != 0u) return;
                reply.push_back(d[UsbDevice::kIfDescOffClass]);
                reply.push_back(d[UsbDevice::kIfDescOffSubClass]);
                reply.push_back(d[UsbDevice::kIfDescOffProtocol]);
                reply.push_back(0u);
            });
        }
    }
    return WriteAll(peer, reply);
}

bool UsbIpServer::AnswerImport(host_platform::HostStream& peer, const uint8_t* busid) {
    std::vector<uint8_t> reply;
    Append16(reply, kUsbIpVersion);
    Append16(reply, kOpRepImport);
    bool ready = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        ready = ready_ && std::strncmp(reinterpret_cast<const char*>(busid), kBusId, kBusIdBytes) == 0;
        Append32(reply, ready ? 0u : 1u);
        if (ready) {
            const std::vector<uint8_t> record = DeviceRecord();
            reply.insert(reply.end(), record.begin(), record.end());
        }
    }
    return WriteAll(peer, reply) && ready;
}

bool UsbIpServer::FlushReplies(host_platform::HostStream& peer) {
    std::deque<std::vector<uint8_t>> out;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        out.swap(replies_);
    }
    for (const std::vector<uint8_t>& reply : out) {
        if (!WriteAll(peer, reply)) return false;
    }
    return true;
}

void UsbIpServer::ServeUrbs(host_platform::HostStream& peer) {
    uint64_t client = 0u;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        client = ++client_;
        replies_.clear();
    }
    while (!stop_ && client_.load() == client) {
        if (!FlushReplies(peer)) break;
        uint32_t                        error = 0u;
        const host_platform::StreamWait wait  = peer.WaitReadable(kReadPollMs, error);
        if (wait == host_platform::StreamWait::kTimeout) continue;
        if (wait != host_platform::StreamWait::kReady) break;
        uint8_t header[kCmdHeaderBytes] = {};
        if (!ReadExact(peer, header, kCmdHeaderBytes)) break;
        const uint32_t command = U32(header, 0u);
        const uint32_t seqnum  = U32(header, kOffSeqnum);
        if (command == kCmdUnlink) {
            const uint32_t victim = U32(header, kOffVictim);
            jobs_->PostToGuestThread(
                [self = shared_from_this(), client, seqnum, victim] { self->Unlink(client, seqnum, victim); });
            continue;
        }
        if (command != kCmdSubmit) {
            LOG(UsbOtg, "[USBIP] client sent command %u\n", command);
            break;
        }
        UsbTransfer transfer;
        transfer.tag         = seqnum;
        transfer.ep          = U32(header, kOffEndpoint);
        transfer.in          = U32(header, kOffDirection) == kDirectionIn;
        transfer.zero_packet = (U32(header, kOffFlags) & kUrbZeroPacket) != 0u;
        std::memcpy(transfer.setup, header + kOffSetup, UsbDevicePort::kSetupBytes);
        const uint32_t length = U32(header, kOffLength);
        if (static_cast<uint64_t>(length) > static_cast<uint64_t>(transfer.data.max_size())) {
            LOG(UsbOtg, "[USBIP] no memory for a %u-byte transfer\n", length);
            break;
        }
        try {
            transfer.data.assign(length, 0u);
        } catch (const std::bad_alloc&) {
            LOG(UsbOtg, "[USBIP] no memory for a %u-byte transfer\n", length);
            break;
        }
        if (!transfer.in && !transfer.data.empty() &&
            !ReadExact(peer, transfer.data.data(), static_cast<uint32_t>(transfer.data.size()))) {
            break;
        }
        if (transfer.ep > kMaxEndpoint) {
            LOG(UsbOtg, "[USBIP] CMD_SUBMIT %u to endpoint %u\n", seqnum, transfer.ep);
            continue;
        }
        jobs_->PostToGuestThread([self = shared_from_this(), client, transfer = std::move(transfer)]() mutable {
            self->Submit(client, std::move(transfer));
        });
    }
    uint64_t expected = client;
    client_.compare_exchange_strong(expected, client + 1u);
    jobs_->PostToGuestThread([self = shared_from_this(), client] { self->EndClient(client); });
}

}
