#pragma once

#include "host_io_endpoint.h"
#include "../../platform/host_stream.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cerfcore {

class HostStreamLink : public HostIoEndpoint {
public:
    HostStreamLink(std::unique_ptr<host_platform::HostStreamSource> source, CerfEmulator& emu);
    ~HostStreamLink() override;

    bool        Start(uint32_t& error) override;
    std::string Address() const override { return address_; }

    void OnGuestTx(const uint8_t* data, size_t n) override;
    void OnBreak(bool on) override;
    void OnOpen() override;
    void OnClose() override;
    void StopHostIo() override;
    void ResendModemInputs() override;
    void PostRestore() override;

private:
    using Stream = host_platform::HostStream;

    void                    ReaderLoop();
    void                    WriterLoop();
    bool                    AcceptClient();
    void                    RefuseExtraClients();
    bool                    ServeClient(Stream& client);
    bool                    WaitRxDrained(Stream& client);
    void                    DropClient(const Stream* expected, const char* why);
    std::shared_ptr<Stream> Client();
    void                    ClearGuestTx();
    void                    DriveModemInputs(bool on);

    bool WaitStopped(uint32_t timeout_ms) override;

    std::unique_ptr<host_platform::HostStreamSource> source_;
    std::string                                      address_;

    std::thread reader_;
    std::thread writer_;

    std::mutex              client_mu_;
    std::shared_ptr<Stream> client_;
    std::atomic<bool>       connected_{false};
    std::atomic<bool>       lines_dirty_{false};
    uint32_t                retry_error_ = 0;

    std::mutex              tx_mu_;
    std::condition_variable tx_cv_;
    std::vector<uint8_t>    tx_buf_;
    bool                    stalled_ = false;

    std::mutex              rx_mu_;
    std::condition_variable rx_cv_;
    bool                    rx_drained_ = false;
};

}
