#include "host_stream_socket.h"

#include "host_network.h"

#include <cerfcore/platform/host_descriptor.h>

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace cerfcore {

namespace host_platform {

namespace {

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

int Fd(uintptr_t socket) { return static_cast<int>(static_cast<intptr_t>(socket)); }

uintptr_t Handle(int fd) { return static_cast<uintptr_t>(static_cast<intptr_t>(fd)); }

bool PeerGone(int code) { return code == EPIPE || code == ECONNRESET || code == ENOTCONN || code == ETIMEDOUT; }

bool SetNoSigPipe(int fd) {
#ifdef SO_NOSIGPIPE
    const int on = 1;
    return ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on) == 0;
#else
    (void)fd;
    return true;
#endif
}

bool SetNoDelay(int fd, int family) {
    if (family != AF_INET && family != AF_INET6) return true;
    const int on = 1;
    return ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on) == 0;
}

class SocketStream final : public HostStream {
public:
    SocketStream(int fd, std::string peer) : fd_(fd), peer_(std::move(peer)) {}
    ~SocketStream() override { ::close(fd_); }

    StreamWait WaitReadable(uint32_t timeout_ms, uint32_t& error) override {
        return WaitStreamSocket(Handle(fd_), kPollReadable, timeout_ms, error);
    }

    StreamIo Read(uint8_t* buf, uint32_t size, uint32_t& got, uint32_t& error) override {
        got = 0;
        for (;;) {
            const ssize_t n = ::recv(fd_, buf, size, 0);
            if (n > 0) {
                got = static_cast<uint32_t>(n);
                return StreamIo::kDone;
            }
            if (n == 0) return StreamIo::kClosed;
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return StreamIo::kDone;
            if (PeerGone(errno)) return StreamIo::kClosed;
            error = static_cast<uint32_t>(errno);
            return StreamIo::kFailed;
        }
    }

    StreamIo Probe(uint32_t& error) override {
        uint8_t byte = 0;
        for (;;) {
            const ssize_t n = ::recv(fd_, &byte, 1, MSG_PEEK);
            if (n > 0) return StreamIo::kDone;
            if (n == 0) return StreamIo::kClosed;
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return StreamIo::kDone;
            if (PeerGone(errno)) return StreamIo::kClosed;
            error = static_cast<uint32_t>(errno);
            return StreamIo::kFailed;
        }
    }

    StreamIo Write(const uint8_t* data, uint32_t size, uint32_t timeout_ms, uint32_t& wrote,
                   uint32_t& error) override {
        wrote = 0;
        while (wrote < size) {
            const StreamWait wait = WaitStreamSocket(Handle(fd_), kPollWritable, timeout_ms, error);
            if (wait == StreamWait::kTimeout) return StreamIo::kDone;
            if (wait == StreamWait::kFailed) return StreamIo::kFailed;
            const ssize_t n = ::send(fd_, data + wrote, size - wrote, kSendFlags);
            if (n >= 0) {
                wrote += static_cast<uint32_t>(n);
                continue;
            }
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            if (PeerGone(errno)) return StreamIo::kClosed;
            error = static_cast<uint32_t>(errno);
            return StreamIo::kFailed;
        }
        return StreamIo::kDone;
    }

    void Shutdown() override { ::shutdown(fd_, SHUT_RDWR); }

    std::string PeerName() const override { return peer_; }

private:
    int         fd_;
    std::string peer_;
};

}

bool ResolveStreamAddresses(const std::string& host, uint16_t port, bool passive,
                            std::vector<StreamSocketAddress>& out, uint32_t& error) {
    addrinfo hints{};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags    = AI_NUMERICSERV | (passive ? AI_PASSIVE : 0);
    addrinfo*         list    = nullptr;
    const std::string service = std::to_string(port);
    const int rc = ::getaddrinfo(host.empty() ? nullptr : host.c_str(), service.c_str(), &hints, &list);
    if (rc != 0) {
        error = static_cast<uint32_t>(rc == EAI_SYSTEM ? errno : rc);
        return false;
    }
    out.clear();
    for (const addrinfo* entry = list; entry != nullptr; entry = entry->ai_next) {
        const auto* first = reinterpret_cast<const uint8_t*>(entry->ai_addr);
        out.push_back(StreamSocketAddress{entry->ai_family, std::vector<uint8_t>(first, first + entry->ai_addrlen)});
    }
    ::freeaddrinfo(list);
    if (out.empty()) {
        error = static_cast<uint32_t>(EAI_NONAME);
        return false;
    }
    return true;
}

std::string StreamAddressText(const StreamSocketAddress& address) {
    if (address.family == AF_UNIX) {
        sockaddr_un unix_address{};
        std::memcpy(&unix_address, address.bytes.data(), std::min(address.bytes.size(), sizeof unix_address));
        return std::string(unix_address.sun_path, ::strnlen(unix_address.sun_path, sizeof unix_address.sun_path));
    }
    char text[INET6_ADDRSTRLEN] = {};
    if (address.family == AF_INET && address.bytes.size() >= sizeof(sockaddr_in)) {
        sockaddr_in v4{};
        std::memcpy(&v4, address.bytes.data(), sizeof v4);
        ::inet_ntop(AF_INET, &v4.sin_addr, text, sizeof text);
        return std::string(text) + ":" + std::to_string(ntohs(v4.sin_port));
    }
    if (address.family == AF_INET6 && address.bytes.size() >= sizeof(sockaddr_in6)) {
        sockaddr_in6 v6{};
        std::memcpy(&v6, address.bytes.data(), sizeof v6);
        ::inet_ntop(AF_INET6, &v6.sin6_addr, text, sizeof text);
        return "[" + std::string(text) + "]:" + std::to_string(ntohs(v6.sin6_port));
    }
    return {};
}

uintptr_t OpenStreamSocket(int family, uint32_t& error) {
    const int fd = ::socket(family, SOCK_STREAM, 0);
    if (fd < 0) {
        error = static_cast<uint32_t>(errno);
        return kNoStreamSocket;
    }
    if (!SetCloseOnExecNonBlocking(fd) || !SetNoSigPipe(fd)) {
        error = static_cast<uint32_t>(errno);
        ::close(fd);
        return kNoStreamSocket;
    }
    return Handle(fd);
}

void CloseStreamSocket(uintptr_t socket) {
    if (socket != kNoStreamSocket) ::close(Fd(socket));
}

bool ListenStreamSocket(uintptr_t socket, const StreamSocketAddress& address, uint32_t& error) {
    const int fd = Fd(socket);
    const int on = 1;
    if ((address.family != AF_UNIX && ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on) != 0) ||
        ::bind(fd, reinterpret_cast<const sockaddr*>(address.bytes.data()),
               static_cast<socklen_t>(address.bytes.size())) != 0 ||
        ::listen(fd, 1) != 0) {
        error = static_cast<uint32_t>(errno);
        return false;
    }
    return true;
}

uintptr_t AcceptStreamSocket(uintptr_t listener, StreamSocketAddress& peer, uint32_t& error) {
    error = 0;
    sockaddr_storage storage{};
    socklen_t        size = sizeof storage;
    int              fd   = -1;
    do {
        fd = ::accept(Fd(listener), reinterpret_cast<sockaddr*>(&storage), &size);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != ECONNABORTED) error = static_cast<uint32_t>(errno);
        return kNoStreamSocket;
    }
    if (!SetCloseOnExecNonBlocking(fd) || !SetNoDelay(fd, storage.ss_family) || !SetNoSigPipe(fd)) {
        error = static_cast<uint32_t>(errno);
        ::close(fd);
        return kNoStreamSocket;
    }
    const auto* first = reinterpret_cast<const uint8_t*>(&storage);
    peer              = StreamSocketAddress{storage.ss_family, std::vector<uint8_t>(first, first + size)};
    return Handle(fd);
}

StreamWait WaitStreamSocket(uintptr_t socket, int events, uint32_t timeout_ms, uint32_t& error) {
    HostPollSet poll_set;
    poll_set.Add(socket, events);
    for (;;) {
        const int ready = poll_set.Wait(static_cast<int>(timeout_ms));
        if (ready > 0) return StreamWait::kReady;
        if (ready == 0) return StreamWait::kTimeout;
        if (errno == EINTR) continue;
        error = static_cast<uint32_t>(errno);
        return StreamWait::kFailed;
    }
}

StreamWait BeginStreamConnect(uintptr_t socket, const StreamSocketAddress& address, uint32_t& error) {
    if (::connect(Fd(socket), reinterpret_cast<const sockaddr*>(address.bytes.data()),
                  static_cast<socklen_t>(address.bytes.size())) == 0)
        return StreamWait::kReady;
    if (errno == EINPROGRESS || errno == EINTR) return StreamWait::kTimeout;
    error = static_cast<uint32_t>(errno);
    return StreamWait::kFailed;
}

StreamWait WaitStreamConnect(uintptr_t socket, uint32_t timeout_ms, uint32_t& error) {
    return WaitStreamSocket(socket, kPollWritable, timeout_ms, error);
}

bool FinishStreamConnect(uintptr_t socket, uint32_t& error) {
    const int fd   = Fd(socket);
    int       code = 0;
    socklen_t size = sizeof code;
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &code, &size) != 0) code = errno;
    if (code != 0) {
        error = static_cast<uint32_t>(code);
        return false;
    }
    sockaddr_storage local{};
    socklen_t        local_size = sizeof local;
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&local), &local_size) != 0 ||
        !SetNoDelay(fd, local.ss_family)) {
        error = static_cast<uint32_t>(errno);
        return false;
    }
    return true;
}

std::unique_ptr<HostStream> NewStreamSocketStream(uintptr_t socket, std::string peer) {
    return std::make_unique<SocketStream>(Fd(socket), std::move(peer));
}

}

}
