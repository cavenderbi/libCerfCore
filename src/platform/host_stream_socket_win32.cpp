#include "host_stream_socket.h"

#include "host_network.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstring>

namespace cerfcore {

namespace host_platform {

namespace {

SOCKET Sock(uintptr_t socket) { return static_cast<SOCKET>(socket); }

bool PeerGone(int code) {
    return code == WSAECONNRESET || code == WSAECONNABORTED || code == WSAENOTCONN || code == WSAESHUTDOWN ||
           code == WSAETIMEDOUT || code == WSAENETRESET;
}

bool SetNoDelay(SOCKET socket, int family) {
    if (family != AF_INET && family != AF_INET6) return true;
    BOOL on = TRUE;
    return setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on) == 0;
}

bool SetNonBlocking(SOCKET socket) {
    u_long on = 1;
    return ioctlsocket(socket, FIONBIO, &on) == 0;
}

class SocketStream final : public HostStream {
public:
    SocketStream(SOCKET socket, std::string peer) : socket_(socket), peer_(std::move(peer)) {}
    ~SocketStream() override { closesocket(socket_); }

    StreamWait WaitReadable(uint32_t timeout_ms, uint32_t& error) override {
        return WaitStreamSocket(static_cast<uintptr_t>(socket_), kPollReadable, timeout_ms, error);
    }

    StreamIo Read(uint8_t* buf, uint32_t size, uint32_t& got, uint32_t& error) override {
        got         = 0;
        const int n = recv(socket_, reinterpret_cast<char*>(buf), static_cast<int>(size), 0);
        if (n > 0) {
            got = static_cast<uint32_t>(n);
            return StreamIo::kDone;
        }
        if (n == 0) return StreamIo::kClosed;
        const int code = WSAGetLastError();
        if (code == WSAEWOULDBLOCK) return StreamIo::kDone;
        if (PeerGone(code)) return StreamIo::kClosed;
        error = static_cast<uint32_t>(code);
        return StreamIo::kFailed;
    }

    StreamIo Probe(uint32_t& error) override {
        char      byte = 0;
        const int n    = recv(socket_, &byte, 1, MSG_PEEK);
        if (n > 0) return StreamIo::kDone;
        if (n == 0) return StreamIo::kClosed;
        const int code = WSAGetLastError();
        if (code == WSAEWOULDBLOCK) return StreamIo::kDone;
        if (PeerGone(code)) return StreamIo::kClosed;
        error = static_cast<uint32_t>(code);
        return StreamIo::kFailed;
    }

    StreamIo Write(const uint8_t* data, uint32_t size, uint32_t timeout_ms, uint32_t& wrote,
                   uint32_t& error) override {
        wrote = 0;
        while (wrote < size) {
            const StreamWait wait =
                WaitStreamSocket(static_cast<uintptr_t>(socket_), kPollWritable, timeout_ms, error);
            if (wait == StreamWait::kTimeout) return StreamIo::kDone;
            if (wait == StreamWait::kFailed) return StreamIo::kFailed;
            const int n = send(socket_, reinterpret_cast<const char*>(data + wrote), static_cast<int>(size - wrote), 0);
            if (n >= 0) {
                wrote += static_cast<uint32_t>(n);
                continue;
            }
            const int code = WSAGetLastError();
            if (code == WSAEWOULDBLOCK) continue;
            if (PeerGone(code)) return StreamIo::kClosed;
            error = static_cast<uint32_t>(code);
            return StreamIo::kFailed;
        }
        return StreamIo::kDone;
    }

    void Shutdown() override { shutdown(socket_, SD_BOTH); }

    std::string PeerName() const override { return peer_; }

private:
    SOCKET      socket_;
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
    const int rc = getaddrinfo(host.empty() ? nullptr : host.c_str(), service.c_str(), &hints, &list);
    if (rc != 0) {
        error = static_cast<uint32_t>(rc);
        return false;
    }
    out.clear();
    for (const addrinfo* entry = list; entry != nullptr; entry = entry->ai_next) {
        const auto* first = reinterpret_cast<const uint8_t*>(entry->ai_addr);
        out.push_back(StreamSocketAddress{entry->ai_family, std::vector<uint8_t>(first, first + entry->ai_addrlen)});
    }
    freeaddrinfo(list);
    if (out.empty()) {
        error = static_cast<uint32_t>(WSAHOST_NOT_FOUND);
        return false;
    }
    return true;
}

std::string StreamAddressText(const StreamSocketAddress& address) {
    char text[INET6_ADDRSTRLEN] = {};
    if (address.family == AF_INET && address.bytes.size() >= sizeof(sockaddr_in)) {
        sockaddr_in v4{};
        memcpy(&v4, address.bytes.data(), sizeof v4);
        inet_ntop(AF_INET, &v4.sin_addr, text, sizeof text);
        return std::string(text) + ":" + std::to_string(ntohs(v4.sin_port));
    }
    if (address.family == AF_INET6 && address.bytes.size() >= sizeof(sockaddr_in6)) {
        sockaddr_in6 v6{};
        memcpy(&v6, address.bytes.data(), sizeof v6);
        inet_ntop(AF_INET6, &v6.sin6_addr, text, sizeof text);
        return "[" + std::string(text) + "]:" + std::to_string(ntohs(v6.sin6_port));
    }
    return {};
}

uintptr_t OpenStreamSocket(int family, uint32_t& error) {
    SOCKET socket = WSASocketW(family, SOCK_STREAM, 0, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    if (socket == INVALID_SOCKET && WSAGetLastError() == WSAEINVAL) {
        socket = WSASocketW(family, SOCK_STREAM, 0, nullptr, 0, 0);
        if (socket != INVALID_SOCKET) SetHandleInformation(reinterpret_cast<HANDLE>(socket), HANDLE_FLAG_INHERIT, 0);
    }
    if (socket == INVALID_SOCKET) {
        error = static_cast<uint32_t>(WSAGetLastError());
        return kNoStreamSocket;
    }
    if (!SetNonBlocking(socket)) {
        error = static_cast<uint32_t>(WSAGetLastError());
        closesocket(socket);
        return kNoStreamSocket;
    }
    return static_cast<uintptr_t>(socket);
}

void CloseStreamSocket(uintptr_t socket) {
    if (socket != kNoStreamSocket) closesocket(Sock(socket));
}

bool ListenStreamSocket(uintptr_t socket, const StreamSocketAddress& address, uint32_t& error) {
    const SOCKET s         = Sock(socket);
    BOOL         exclusive = TRUE;
    if (setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof exclusive) !=
            0 ||
        bind(s, reinterpret_cast<const sockaddr*>(address.bytes.data()), static_cast<int>(address.bytes.size())) != 0 ||
        listen(s, 1) != 0) {
        error = static_cast<uint32_t>(WSAGetLastError());
        return false;
    }
    return true;
}

uintptr_t AcceptStreamSocket(uintptr_t listener, StreamSocketAddress& peer, uint32_t& error) {
    error = 0;
    sockaddr_storage storage{};
    int              size   = sizeof storage;
    const SOCKET     socket = accept(Sock(listener), reinterpret_cast<sockaddr*>(&storage), &size);
    if (socket == INVALID_SOCKET) {
        const int code = WSAGetLastError();
        if (code != WSAEWOULDBLOCK && code != WSAECONNRESET) error = static_cast<uint32_t>(code);
        return kNoStreamSocket;
    }
    SetHandleInformation(reinterpret_cast<HANDLE>(socket), HANDLE_FLAG_INHERIT, 0);
    if (!SetNonBlocking(socket) || !SetNoDelay(socket, storage.ss_family)) {
        error = static_cast<uint32_t>(WSAGetLastError());
        closesocket(socket);
        return kNoStreamSocket;
    }
    const auto* first = reinterpret_cast<const uint8_t*>(&storage);
    peer              = StreamSocketAddress{storage.ss_family, std::vector<uint8_t>(first, first + size)};
    return static_cast<uintptr_t>(socket);
}

StreamWait WaitStreamSocket(uintptr_t socket, int events, uint32_t timeout_ms, uint32_t& error) {
    HostPollSet poll_set;
    poll_set.Add(socket, events);
    const int ready = poll_set.Wait(static_cast<int>(timeout_ms));
    if (ready > 0) return StreamWait::kReady;
    if (ready == 0) return StreamWait::kTimeout;
    error = static_cast<uint32_t>(WSAGetLastError());
    return StreamWait::kFailed;
}

StreamWait BeginStreamConnect(uintptr_t socket, const StreamSocketAddress& address, uint32_t& error) {
    if (connect(Sock(socket), reinterpret_cast<const sockaddr*>(address.bytes.data()),
                static_cast<int>(address.bytes.size())) == 0)
        return StreamWait::kReady;
    const int code = WSAGetLastError();
    if (code == WSAEWOULDBLOCK) return StreamWait::kTimeout;
    error = static_cast<uint32_t>(code);
    return StreamWait::kFailed;
}

StreamWait WaitStreamConnect(uintptr_t socket, uint32_t timeout_ms, uint32_t& error) {
    const SOCKET s = Sock(socket);
    fd_set       writable;
    fd_set       failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(s, &writable);
    FD_SET(s, &failed);
    timeval   timeout{static_cast<long>(timeout_ms / 1000u), static_cast<long>((timeout_ms % 1000u) * 1000u)};
    const int ready = select(0, nullptr, &writable, &failed, &timeout);
    if (ready > 0) return StreamWait::kReady;
    if (ready == 0) return StreamWait::kTimeout;
    error = static_cast<uint32_t>(WSAGetLastError());
    return StreamWait::kFailed;
}

bool FinishStreamConnect(uintptr_t socket, uint32_t& error) {
    const SOCKET s    = Sock(socket);
    int          code = 0;
    int          size = sizeof code;
    if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&code), &size) != 0) code = WSAGetLastError();
    if (code != 0) {
        error = static_cast<uint32_t>(code);
        return false;
    }
    sockaddr_storage local{};
    int              local_size = sizeof local;
    if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &local_size) != 0 || !SetNoDelay(s, local.ss_family)) {
        error = static_cast<uint32_t>(WSAGetLastError());
        return false;
    }
    return true;
}

std::unique_ptr<HostStream> NewStreamSocketStream(uintptr_t socket, std::string peer) {
    return std::make_unique<SocketStream>(Sock(socket), std::move(peer));
}

}

}
