#include "../src/peripherals/serial/serial_link_spec.h"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace {

using cerfcore::SerialLinkKind;
using cerfcore::SerialLinkSpec;

void Check(bool ok, const char* name, int& failures) {
    if (ok) return;
    std::printf("FAIL %s\n", name);
    ++failures;
}

bool Parses(const std::string& text, SerialLinkKind kind, const std::string& name, uint16_t port) {
    const SerialLinkSpec spec = SerialLinkSpec::Parse(text);
    return spec.kind == kind && spec.name == name && spec.port == port;
}

bool RoundTrips(const std::string& text) { return SerialLinkSpec::Parse(text).Text() == text; }

bool Addresses(const std::string& text, const std::string& address) {
    return SerialLinkSpec::Parse(text).Address() == address;
}

bool TcpRefuses(const std::string& address) {
    return !SerialLinkSpec::Tcp(SerialLinkKind::kTcpListen, address).has_value();
}

}

int main() {
    int failures = 0;

    Check(Parses("COM3", SerialLinkKind::kHostPort, "COM3", 0), "host port name", failures);
    Check(Parses("/dev/ttyUSB0", SerialLinkKind::kHostPort, "/dev/ttyUSB0", 0), "host port path", failures);
    Check(Parses("pty", SerialLinkKind::kPseudoTerminal, "", 0), "pseudo-terminal", failures);
    Check(Parses("pipe:cerf", SerialLinkKind::kPipe, "cerf", 0), "pipe", failures);
    Check(Parses("tcp-listen:127.0.0.1:9991", SerialLinkKind::kTcpListen, "127.0.0.1", 9991), "listen", failures);
    Check(Parses("tcp-connect:example.com:2000", SerialLinkKind::kTcpConnect, "example.com", 2000), "connect",
          failures);
    Check(Parses("tcp-listen:[::1]:9991", SerialLinkKind::kTcpListen, "::1", 9991), "bracketed IPv6", failures);

    Check(RoundTrips("COM3"), "host port text", failures);
    Check(RoundTrips("pty"), "pseudo-terminal text", failures);
    Check(RoundTrips("pipe:\\\\.\\pipe\\cerf"), "pipe text", failures);
    Check(RoundTrips("tcp-listen:0.0.0.0:1"), "listen text", failures);
    Check(RoundTrips("tcp-connect:[::1]:65535"), "IPv6 text", failures);

    Check(Addresses("COM3", "COM3"), "host port address", failures);
    Check(Addresses("pty", "pty"), "pseudo-terminal address", failures);
    Check(Addresses("pipe:/tmp/cerf.sock", "/tmp/cerf.sock"), "pipe address", failures);
    Check(Addresses("tcp-listen:127.0.0.1:9991", "127.0.0.1:9991"), "listen address", failures);
    Check(Addresses("tcp-connect:[::1]:2000", "[::1]:2000"), "IPv6 address", failures);

    const std::optional<SerialLinkSpec> bare = SerialLinkSpec::Tcp(SerialLinkKind::kTcpListen, "9991");
    Check(bare && bare->name == "127.0.0.1" && bare->port == 9991, "bare port takes loopback", failures);

    Check(TcpRefuses("127.0.0.1:0"), "port 0", failures);
    Check(TcpRefuses("127.0.0.1:65536"), "port above 65535", failures);
    Check(TcpRefuses("127.0.0.1:"), "empty port", failures);
    Check(TcpRefuses("127.0.0.1:99a"), "port with a letter", failures);
    Check(TcpRefuses(":9991"), "empty host", failures);
    Check(TcpRefuses("fe80::1:9991"), "unbracketed IPv6", failures);
    Check(TcpRefuses("[::1]9991"), "bracket without a colon", failures);
    Check(TcpRefuses("[]:9991"), "empty bracketed host", failures);

    if (failures == 0) std::printf("serial_link_spec_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
