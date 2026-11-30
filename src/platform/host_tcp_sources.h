#pragma once

#include "host_stream.h"

#include <cstdint>
#include <memory>
#include <string>

namespace cerfcore {

namespace host_platform {

std::string HostPortText(const std::string& host, uint16_t port);

std::unique_ptr<HostStreamSource> NewTcpListener(std::string host, uint16_t port);
std::unique_ptr<HostStreamSource> NewTcpConnector(std::string host, uint16_t port);

}

}
