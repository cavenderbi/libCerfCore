#pragma once

#include <cerfcore/host/machine_socket.h>

#include <cstdint>
#include <optional>
#include <string>

namespace cerfcore {

struct SerialLinkSpec {
    SerialLinkKind kind = SerialLinkKind::kHostPort;
    std::string    name;
    uint16_t       port = 0;

    std::string Text() const;
    std::string Address() const;

    static SerialLinkSpec                Parse(const std::string& text);
    static std::optional<SerialLinkSpec> Tcp(SerialLinkKind kind, const std::string& address);
};

}
