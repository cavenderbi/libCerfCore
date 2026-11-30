#pragma once

#include "host_stream.h"
#include "host_stream_socket.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cerfcore {

namespace host_platform {

class ListeningStreamSource : public HostStreamSource {
public:
    ~ListeningStreamSource() override;

    StreamWait AcceptPeer(uint32_t timeout_ms, std::unique_ptr<HostStream>& peer, uint32_t& error) override;
    std::vector<std::string> RefuseWaiting() override;

protected:
    bool Listen(const StreamSocketAddress& address, uint32_t& error);

private:
    std::string PeerText(const StreamSocketAddress& from) const;

    uintptr_t socket_ = kNoStreamSocket;
};

}

}
