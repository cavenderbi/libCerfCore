#include "serial_link_spec.h"

#include "../../platform/host_tcp_sources.h"

#include <cstddef>

namespace cerfcore {

namespace {

constexpr char     kTcpListenPrefix[]  = "tcp-listen:";
constexpr char     kTcpConnectPrefix[] = "tcp-connect:";
constexpr char     kPipePrefix[]       = "pipe:";
constexpr char     kPseudoTerminal[]   = "pty";

bool StartsWith(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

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
    std::optional<host_platform::HostPortAddress> parsed = host_platform::ParseHostPort(address);
    if (!parsed) return std::nullopt;
    return SerialLinkSpec{kind, std::move(parsed->host), parsed->port};
}

}
