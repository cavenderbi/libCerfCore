#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cerfcore {

namespace host_platform {

enum class StreamWait { kReady, kTimeout, kRetryLater, kFailed };
enum class StreamIo { kDone, kClosed, kFailed };

class HostStream {
public:
    virtual ~HostStream() = default;

    virtual StreamWait  WaitReadable(uint32_t timeout_ms, uint32_t& error) = 0;
    virtual StreamIo    Read(uint8_t* buf, uint32_t size, uint32_t& got, uint32_t& error) = 0;
    virtual StreamIo    Probe(uint32_t& error) = 0;
    virtual StreamIo    Write(const uint8_t* data, uint32_t size, uint32_t timeout_ms, uint32_t& wrote,
                              uint32_t& error) = 0;
    virtual void        Shutdown() = 0;
    virtual std::string PeerName() const = 0;
};

class HostStreamSource {
public:
    virtual ~HostStreamSource() = default;

    virtual bool        Start(uint32_t& error) = 0;
    virtual std::string Address() const = 0;
    virtual StreamWait  AcceptPeer(uint32_t timeout_ms, std::unique_ptr<HostStream>& peer, uint32_t& error) = 0;
    virtual std::vector<std::string> RefuseWaiting() { return {}; }
};

}

}
