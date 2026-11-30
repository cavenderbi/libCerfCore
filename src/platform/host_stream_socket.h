#pragma once

#include "host_stream.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cerfcore {

namespace host_platform {

inline constexpr uintptr_t kNoStreamSocket = ~static_cast<uintptr_t>(0);

struct StreamSocketAddress {
    int                  family = 0;
    std::vector<uint8_t> bytes;
};

bool        ResolveStreamAddresses(const std::string& host, uint16_t port, bool passive,
                                   std::vector<StreamSocketAddress>& out, uint32_t& error);
std::string StreamAddressText(const StreamSocketAddress& address);

uintptr_t  OpenStreamSocket(int family, uint32_t& error);
void       CloseStreamSocket(uintptr_t socket);
bool       ListenStreamSocket(uintptr_t socket, const StreamSocketAddress& address, uint32_t& error);
uintptr_t  AcceptStreamSocket(uintptr_t listener, StreamSocketAddress& peer, uint32_t& error);
StreamWait WaitStreamSocket(uintptr_t socket, int events, uint32_t timeout_ms, uint32_t& error);

StreamWait BeginStreamConnect(uintptr_t socket, const StreamSocketAddress& address, uint32_t& error);
StreamWait WaitStreamConnect(uintptr_t socket, uint32_t timeout_ms, uint32_t& error);
bool       FinishStreamConnect(uintptr_t socket, uint32_t& error);

std::unique_ptr<HostStream> NewStreamSocketStream(uintptr_t socket, std::string peer);

}

}
