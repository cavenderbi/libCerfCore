#include "serial_link_spec.h"

#include "../../platform/host_tcp_sources.h"

#include <cstddef>

namespace cerfcore {

namespace {

constexpr char     kTcpListenPrefix[]  = "tcp-listen:";
constexpr char     kTcpConnectPrefix[] = "tcp-connect:";
constexpr char     kPipePrefix[]       = "pipe:";
constexpr char     kPseudoTerminal[]   = "pty";
constexpr char     kLoopback[]         = "127.0.0.1";
constexpr size_t   kPortDigitsMax      = 5;
constexpr unsigned kPortMax            = 65535;

bool StartsWith(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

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

}

std::string SerialLinkSpec::Text() const {
    switch (kind) {
        case SerialLinkKind::kHostPort:       return name;
        case SerialLinkKind::kTcpListen:      return kTcpListenPrefix + Address();
        case SerialLinkKind::kTcpConnect:     return kTcpConnectPrefix + Address();
        case SerialLinkKind::kPipe:           return kPipePrefix + name;
        case SerialLinkKind::kPseudoTerminal: return kPseudoTerminal;
    }
    return name;
}

std::string SerialLinkSpec::Address() const {
    switch (kind) {
        case SerialLinkKind::kTcpListen:
        case SerialLinkKind::kTcpConnect:     return host_platform::HostPortText(name, port);
        case SerialLinkKind::kPseudoTerminal: return kPseudoTerminal;
        case SerialLinkKind::kHostPort:
        case SerialLinkKind::kPipe:           break;
    }
    return name;
}

SerialLinkSpec SerialLinkSpec::Parse(const std::string& text) {
    if (text == kPseudoTerminal) return SerialLinkSpec{SerialLinkKind::kPseudoTerminal, {}, 0};
    if (StartsWith(text, kPipePrefix))
        return SerialLinkSpec{SerialLinkKind::kPipe, text.substr(sizeof kPipePrefix - 1u), 0};
    std::optional<SerialLinkSpec> tcp;
    if (StartsWith(text, kTcpListenPrefix))
        tcp = Tcp(SerialLinkKind::kTcpListen, text.substr(sizeof kTcpListenPrefix - 1u));
    if (StartsWith(text, kTcpConnectPrefix))
        tcp = Tcp(SerialLinkKind::kTcpConnect, text.substr(sizeof kTcpConnectPrefix - 1u));
    if (tcp) return *tcp;
    return SerialLinkSpec{SerialLinkKind::kHostPort, text, 0};
}

std::optional<SerialLinkSpec> SerialLinkSpec::Tcp(SerialLinkKind kind, const std::string& address) {
    std::string host = kLoopback;
    std::string port = address;
    if (!address.empty() && address.front() == '[') {
        const size_t close = address.find("]:");
        if (close == std::string::npos) return std::nullopt;
        host = address.substr(1, close - 1u);
        port = address.substr(close + 2u);
    } else if (const size_t colon = address.rfind(':'); colon != std::string::npos) {
        host = address.substr(0, colon);
        port = address.substr(colon + 1u);
        if (host.find(':') != std::string::npos) return std::nullopt;
    }
    const std::optional<uint16_t> number = ParsePort(port);
    if (host.empty() || !number) return std::nullopt;
    return SerialLinkSpec{kind, std::move(host), *number};
}

}
