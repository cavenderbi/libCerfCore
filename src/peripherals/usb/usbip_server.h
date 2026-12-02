#pragma once

#include "usb_host_link.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace cerfcore {

class CerfEmulator;
class DeferredJobs;

namespace host_platform {
class HostStream;
class HostStreamSource;
}

class UsbIpServer : public std::enable_shared_from_this<UsbIpServer> {
public:
    explicit UsbIpServer(CerfEmulator& emu);
    ~UsbIpServer();

    using ListenerFailed = std::function<void(const std::string& address, uint32_t error)>;

    void        Bind(UsbHostLink& link, ListenerFailed failed);
    bool        Start(const std::string& host, uint16_t port, uint32_t& error);
    void        Stop();
    std::string Address() const;

    void LinkEnumerated(const UsbEnumeration& enumeration);
    void LinkLost();
    void TransferDone(const UsbTransfer& transfer, UsbTransferStatus status);

private:
    void Serve();
    void ServePeer(host_platform::HostStream& peer);
    bool ReadExact(host_platform::HostStream& peer, uint8_t* dst, uint32_t size);
    bool WriteAll(host_platform::HostStream& peer, const std::vector<uint8_t>& bytes);
    bool AnswerDeviceList(host_platform::HostStream& peer);
    bool AnswerImport(host_platform::HostStream& peer, const uint8_t* busid);
    void ServeUrbs(host_platform::HostStream& peer);
    bool FlushReplies(host_platform::HostStream& peer);
    std::vector<uint8_t> DeviceRecord() const;

    void Submit(uint64_t client, UsbTransfer transfer);
    void Unlink(uint64_t client, uint32_t seqnum, uint32_t victim);
    void EndClient(uint64_t client);
    void DropOutstanding();
    void QueueReply(uint64_t client, std::vector<uint8_t> bytes);

    CerfEmulator&                                    emu_;
    DeferredJobs*                                    jobs_ = nullptr;
    UsbHostLink*                                     link_ = nullptr;
    ListenerFailed                                   failed_;
    mutable std::mutex                               listener_mtx_;
    std::unique_ptr<host_platform::HostStreamSource> listener_;
    std::thread                                      thread_;
    std::atomic<bool>                                stop_{false};
    std::atomic<uint64_t>                            client_{0};

    mutable std::mutex   mtx_;
    std::deque<std::vector<uint8_t>> replies_;
    UsbEnumeration       enumeration_;
    bool                 ready_ = false;

    std::set<uint32_t> outstanding_;
    uint64_t           active_ = 0u;
};

}
