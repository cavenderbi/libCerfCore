#include "host_listening_stream_source.h"

#include "host_network.h"

namespace cerfcore {

namespace host_platform {

ListeningStreamSource::~ListeningStreamSource() { CloseStreamSocket(socket_); }

bool ListeningStreamSource::Listen(const StreamSocketAddress& address, uint32_t& error) {
    const uintptr_t socket = OpenStreamSocket(address.family, error);
    if (socket == kNoStreamSocket) return false;
    if (!ListenStreamSocket(socket, address, error)) {
        CloseStreamSocket(socket);
        return false;
    }
    socket_ = socket;
    return true;
}

std::string ListeningStreamSource::PeerText(const StreamSocketAddress& from) const {
    const std::string text = StreamAddressText(from);
    return text.empty() ? Address() : text;
}

StreamWait ListeningStreamSource::AcceptPeer(uint32_t timeout_ms, std::unique_ptr<HostStream>& peer,
                                             uint32_t& error) {
    const StreamWait wait = WaitStreamSocket(socket_, kPollReadable, timeout_ms, error);
    if (wait != StreamWait::kReady) return wait;
    StreamSocketAddress from;
    const uintptr_t     accepted = AcceptStreamSocket(socket_, from, error);
    if (accepted == kNoStreamSocket) return error == 0 ? StreamWait::kTimeout : StreamWait::kRetryLater;
    peer = NewStreamSocketStream(accepted, PeerText(from));
    return StreamWait::kReady;
}

std::vector<std::string> ListeningStreamSource::RefuseWaiting() {
    std::vector<std::string> refused;
    uint32_t                 error = 0;
    while (WaitStreamSocket(socket_, kPollReadable, 0, error) == StreamWait::kReady) {
        StreamSocketAddress from;
        const uintptr_t     extra = AcceptStreamSocket(socket_, from, error);
        if (extra == kNoStreamSocket) break;
        CloseStreamSocket(extra);
        refused.push_back(PeerText(from));
    }
    return refused;
}

}

}
