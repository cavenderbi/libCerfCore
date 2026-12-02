#include "host_tcp_sources.h"

#include "host_listening_stream_source.h"
#include "host_network.h"
#include "host_stream_socket.h"

#include <utility>
#include <vector>

namespace cerfcore {

namespace host_platform {

namespace {

constexpr char     kLoopback[]    = "127.0.0.1";
constexpr size_t   kPortDigitsMax = 5;
constexpr unsigned kPortMax       = 65535;

std::optional<uint16_t> ParsePort(const std::string& text) {
    if (text.empty() || text.size() > kPortDigitsMax) return std::nullopt;
    unsigned value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10u + static_cast<unsigned>(c - '0');
    }
    if (value == 0 || value > kPortMax) return std::nullopt;
    return static_cast<uint16_t>(value);
}

bool StartSockets(uint32_t& error) {
    int code = 0;
    if (StartNetworking(code)) return true;
    error = static_cast<uint32_t>(code);
    return false;
}

class TcpListener final : public ListeningStreamSource {
public:
    TcpListener(std::string host, uint16_t port) : host_(std::move(host)), port_(port) {}

    bool Start(uint32_t& error) override {
        if (!StartSockets(error)) return false;
        std::vector<StreamSocketAddress> addresses;
        if (!ResolveStreamAddresses(host_, port_, true, addresses, error)) return false;
        for (const StreamSocketAddress& address : addresses) {
            if (!Listen(address, error)) continue;
            bound_ = StreamAddressText(address);
            return true;
        }
        return false;
    }

    std::string Address() const override { return bound_; }

private:
    std::string host_;
    uint16_t    port_;
    std::string bound_;
};

class TcpConnector final : public HostStreamSource {
public:
    TcpConnector(std::string host, uint16_t port) : host_(std::move(host)), port_(port) {}
    ~TcpConnector() override { CloseStreamSocket(pending_); }

    bool Start(uint32_t& error) override { return StartSockets(error); }

    std::string Address() const override { return HostPortText(host_, port_); }

    StreamWait AcceptPeer(uint32_t timeout_ms, std::unique_ptr<HostStream>& peer, uint32_t& error) override {
        if (pending_ == kNoStreamSocket) {
            if (!ResolveStreamAddresses(host_, port_, false, targets_, error)) return StreamWait::kRetryLater;
            next_ = 0;
            if (!BeginNextAttempt(error)) return StreamWait::kRetryLater;
        }
        for (;;) {
            const StreamWait wait = WaitStreamConnect(pending_, timeout_ms, error);
            if (wait == StreamWait::kTimeout) return StreamWait::kTimeout;
            if (wait == StreamWait::kReady && FinishStreamConnect(pending_, error)) {
                peer     = NewStreamSocketStream(pending_, StreamAddressText(targets_[next_ - 1u]));
                pending_ = kNoStreamSocket;
                return StreamWait::kReady;
            }
            CloseStreamSocket(pending_);
            pending_ = kNoStreamSocket;
            if (!BeginNextAttempt(error)) return StreamWait::kRetryLater;
        }
    }

private:
    bool BeginNextAttempt(uint32_t& error) {
        while (next_ < targets_.size()) {
            const StreamSocketAddress& target = targets_[next_++];
            const uintptr_t            socket = OpenStreamSocket(target.family, error);
            if (socket == kNoStreamSocket) continue;
            const StreamWait begun = BeginStreamConnect(socket, target, error);
            if (begun != StreamWait::kFailed) {
                pending_ = socket;
                return true;
            }
            CloseStreamSocket(socket);
        }
        return false;
    }

    std::string                      host_;
    uint16_t                         port_;
    std::vector<StreamSocketAddress> targets_;
    size_t                           next_    = 0;
    uintptr_t                        pending_ = kNoStreamSocket;
};

}

std::string HostPortText(const std::string& host, uint16_t port) {
    const bool bracket = host.find(':') != std::string::npos;
    return (bracket ? "[" + host + "]" : host) + ":" + std::to_string(port);
}

std::optional<HostPortAddress> ParseHostPort(const std::string& text) {
    std::string host = kLoopback;
    std::string port = text;
    if (!text.empty() && text.front() == '[') {
        const size_t close = text.find("]:");
        if (close == std::string::npos) return std::nullopt;
        host = text.substr(1, close - 1u);
        port = text.substr(close + 2u);
    } else if (const size_t colon = text.rfind(':'); colon != std::string::npos) {
        host = text.substr(0, colon);
        port = text.substr(colon + 1u);
        if (host.find(':') != std::string::npos) return std::nullopt;
    }
    const std::optional<uint16_t> number = ParsePort(port);
    if (host.empty() || !number) return std::nullopt;
    return HostPortAddress{std::move(host), *number};
}

std::unique_ptr<HostStreamSource> NewTcpListener(std::string host, uint16_t port) {
    return std::make_unique<TcpListener>(std::move(host), port);
}

std::unique_ptr<HostStreamSource> NewTcpConnector(std::string host, uint16_t port) {
    return std::make_unique<TcpConnector>(std::move(host), port);
}

}

}
