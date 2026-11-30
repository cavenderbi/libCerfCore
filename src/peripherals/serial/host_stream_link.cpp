#include "host_stream_link.h"

#include "serial_line.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/instance_threads.h>
#include <cerfcore/core/log.h>

#include <chrono>
#include <utility>

namespace cerfcore {

namespace {

constexpr uint32_t kPollMs         = 50;
constexpr uint32_t kRetryMs        = 1000;
constexpr uint32_t kWriteTimeoutMs = 2000;
constexpr size_t   kRxChunk        = 512;

using host_platform::StreamIo;
using host_platform::StreamWait;

}

HostStreamLink::HostStreamLink(std::unique_ptr<host_platform::HostStreamSource> source, CerfEmulator& emu)
    : HostIoEndpoint(emu), source_(std::move(source)) {}

HostStreamLink::~HostStreamLink() { OnClose(); }

bool HostStreamLink::Start(uint32_t& error) {
    if (!source_->Start(error)) return false;
    address_ = source_->Address();
    LOG(Periph, "[SerialLink] host side ready at %s\n", address_.c_str());
    return true;
}

bool HostStreamLink::WaitStopped(uint32_t timeout_ms) {
    std::unique_lock<std::mutex> lk(rx_mu_);
    rx_cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), [this] { return !running_.load(); });
    return !running_.load();
}

void HostStreamLink::DriveModemInputs(bool on) { uart_->SetModemInputs(on, on, false, on); }

void HostStreamLink::OnOpen() {
    if (running_.load()) return;
    DriveModemInputs(false);
    lines_dirty_.store(false);
    uart_->SetRxDrainCallback([this] {
        {
            std::lock_guard<std::mutex> lk(rx_mu_);
            rx_drained_ = true;
        }
        rx_cv_.notify_all();
    });

    InstanceThreads& threads = emu_.Get<InstanceThreads>();
    running_ = true;
    reader_  = threads.Start([this] { ReaderLoop(); });
    writer_  = threads.Start([this] { WriterLoop(); });
}

void HostStreamLink::OnClose() {
    StopHostIo();
    if (uart_) DriveModemInputs(false);
}

void HostStreamLink::StopHostIo() {
    if (uart_) uart_->SetRxDrainCallback(nullptr);
    running_.store(false);
    DropClient(nullptr, "stopped");
    { std::lock_guard<std::mutex> lk(tx_mu_); }
    tx_cv_.notify_all();
    { std::lock_guard<std::mutex> lk(rx_mu_); }
    rx_cv_.notify_all();
    if (writer_.joinable()) writer_.join();
    if (reader_.joinable()) reader_.join();
}

void HostStreamLink::ResendModemInputs() { lines_dirty_.store(true); }

void HostStreamLink::PostRestore() {
    if (!running_.load()) {
        OnOpen();
        return;
    }
    lines_dirty_.store(true);
}

void HostStreamLink::OnBreak(bool) {}

void HostStreamLink::OnGuestTx(const uint8_t* data, size_t n) {
    if (n == 0 || !connected_.load()) return;
    {
        std::lock_guard<std::mutex> lk(tx_mu_);
        tx_buf_.insert(tx_buf_.end(), data, data + n);
    }
    tx_cv_.notify_one();
}

std::shared_ptr<HostStreamLink::Stream> HostStreamLink::Client() {
    std::lock_guard<std::mutex> lk(client_mu_);
    return client_;
}

void HostStreamLink::ClearGuestTx() {
    std::lock_guard<std::mutex> lk(tx_mu_);
    tx_buf_.clear();
}

void HostStreamLink::DropClient(const Stream* expected, const char* why) {
    std::shared_ptr<Stream> gone;
    {
        std::lock_guard<std::mutex> lk(client_mu_);
        if (!client_ || (expected != nullptr && client_.get() != expected)) return;
        gone = std::move(client_);
        gone->Shutdown();
    }
    connected_.store(false);
    ClearGuestTx();
    lines_dirty_.store(true);
    LOG(Periph, "[SerialLink] %s disconnected from %s (%s)\n", gone->PeerName().c_str(), address_.c_str(), why);
}

bool HostStreamLink::AcceptClient() {
    std::unique_ptr<Stream> peer;
    uint32_t                error = 0;
    const StreamWait        wait  = source_->AcceptPeer(kPollMs, peer, error);
    if (wait == StreamWait::kTimeout) return true;
    if (wait == StreamWait::kRetryLater) {
        if (error != retry_error_) {
            retry_error_ = error;
            LOG(Periph, "[SerialLink] %s has no peer yet (err %u)\n", address_.c_str(), error);
        }
        return !WaitStopped(kRetryMs);
    }
    if (wait == StreamWait::kFailed) {
        LOG(Caution, "[SerialLink] %s stopped taking peers (err %u)\n", address_.c_str(), error);
        ReportDead("link_failed", error);
        return false;
    }
    retry_error_ = 0;
    LOG(Periph, "[SerialLink] %s connected to %s\n", peer->PeerName().c_str(), address_.c_str());
    ClearGuestTx();
    {
        std::lock_guard<std::mutex> lk(client_mu_);
        client_ = std::move(peer);
    }
    connected_.store(true);
    lines_dirty_.store(true);
    return true;
}

void HostStreamLink::RefuseExtraClients() {
    for (const std::string& name : source_->RefuseWaiting())
        LOG(Periph, "[SerialLink] refused %s: %s already has a peer\n", name.c_str(), address_.c_str());
}

bool HostStreamLink::WaitRxDrained(Stream& client) {
    {
        std::unique_lock<std::mutex> lk(rx_mu_);
        rx_cv_.wait_for(lk, std::chrono::milliseconds(kPollMs), [this] { return rx_drained_ || !running_.load(); });
    }
    uint32_t       error = 0;
    const StreamIo probed = client.Probe(error);
    if (probed == StreamIo::kClosed) DropClient(&client, "closed by peer");
    if (probed == StreamIo::kFailed) {
        LOG(Caution, "[SerialLink] %s probe failed (err %u)\n", address_.c_str(), error);
        DropClient(&client, "probe failed");
    }
    return running_.load();
}

bool HostStreamLink::ServeClient(Stream& client) {
    {
        std::lock_guard<std::mutex> lk(rx_mu_);
        rx_drained_ = false;
    }
    bool room = false;
    if (!WithGuestAccess([&] { room = uart_->RxEmpty(); })) return false;
    if (!room) return WaitRxDrained(client);

    uint32_t         error = 0;
    const StreamWait wait  = client.WaitReadable(kPollMs, error);
    if (wait == StreamWait::kTimeout) return true;
    if (wait == StreamWait::kFailed) {
        LOG(Caution, "[SerialLink] %s wait failed (err %u)\n", address_.c_str(), error);
        DropClient(&client, "wait failed");
        return true;
    }

    uint8_t        buf[kRxChunk];
    uint32_t       got    = 0;
    const StreamIo result = client.Read(buf, sizeof buf, got, error);
    if (result == StreamIo::kClosed) {
        DropClient(&client, "closed by peer");
        return true;
    }
    if (result == StreamIo::kFailed) {
        LOG(Caution, "[SerialLink] %s read failed (err %u)\n", address_.c_str(), error);
        DropClient(&client, "read failed");
        return true;
    }
    if (got == 0) return true;
    return WithGuestAccess([&] { uart_->PushRx(buf, got); });
}

void HostStreamLink::ReaderLoop() {
    while (running_.load()) {
        if (lines_dirty_.exchange(false)) {
            const bool on = connected_.load();
            if (!WithGuestAccess([&] { DriveModemInputs(on); })) break;
        }
        const std::shared_ptr<Stream> client = Client();
        if (!client) {
            if (!AcceptClient()) break;
            continue;
        }
        RefuseExtraClients();
        if (!ServeClient(*client)) break;
    }
}

void HostStreamLink::WriterLoop() {
    std::vector<uint8_t> local;
    for (;;) {
        std::shared_ptr<Stream> client;
        {
            std::unique_lock<std::mutex> lk(tx_mu_);
            tx_cv_.wait(lk, [this] { return !tx_buf_.empty() || !running_.load(); });
            if (!running_.load()) return;
            local.swap(tx_buf_);
            client = Client();
        }
        if (client) {
            const uint32_t size   = static_cast<uint32_t>(local.size());
            uint32_t       wrote  = 0;
            uint32_t       error  = 0;
            const StreamIo result = client->Write(local.data(), size, kWriteTimeoutMs, wrote, error);
            if (result == StreamIo::kClosed) {
                DropClient(client.get(), "closed by peer");
            } else if (result == StreamIo::kFailed) {
                LOG(Caution, "[SerialLink] %s write failed (err %u)\n", address_.c_str(), error);
                DropClient(client.get(), "write failed");
            } else if (wrote < size && !stalled_) {
                stalled_ = true;
                LOG(Periph, "[SerialLink] %s stopped reading, guest TX is dropped (%u of %u bytes lost)\n",
                    address_.c_str(), size - wrote, size);
            } else if (wrote == size && stalled_) {
                stalled_ = false;
                LOG(Periph, "[SerialLink] %s reads again\n", address_.c_str());
            }
        }
        local.clear();
    }
}

}
