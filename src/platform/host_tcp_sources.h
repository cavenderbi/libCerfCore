#pragma once

#include "host_stream.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace cerfcore {

namespace host_platform {

struct HostPortAddress {
    std::string host;
    uint16_t    port = 0;
};

std::string                    HostPortText(const std::string& host, uint16_t port);
std::optional<HostPortAddress> ParseHostPort(const std::string& text);

std::unique_ptr<HostStreamSource> NewTcpListener(std::string host, uint16_t port);
std::unique_ptr<HostStreamSource> NewTcpConnector(std::string host, uint16_t port);

}

}
