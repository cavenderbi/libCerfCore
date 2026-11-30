#include "host_pseudo_terminal.h"

#include "host_network.h"
#include "host_stream_socket.h"

#include <cerfcore/platform/host_descriptor.h>

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

namespace cerfcore {

namespace host_platform {

namespace {

uintptr_t Handle(int fd) { return static_cast<uintptr_t>(static_cast<intptr_t>(fd)); }

bool HungUp(int fd) {
    HostPollSet poll_set;
    poll_set.Add(Handle(fd), kPollReadable);
    return poll_set.Wait(0) > 0 && (poll_set.Revents(0) & kPollHangUp) != 0;
}

class PseudoTerminalStream final : public HostStream {
public:
    PseudoTerminalStream(int master, std::string path, int wake_read, int wake_write)
        : master_(master), path_(std::move(path)), wake_read_(wake_read), wake_write_(wake_write) {}

    ~PseudoTerminalStream() override {
        ::close(wake_read_);
        ::close(wake_write_);
    }

    StreamWait WaitReadable(uint32_t timeout_ms, uint32_t& error) override {
        return WaitStreamSocket(Handle(master_), kPollReadable, timeout_ms, error);
    }

    StreamIo Read(uint8_t* buf, uint32_t size, uint32_t& got, uint32_t& error) override {
        got = 0;
        for (;;) {
            const ssize_t n = ::read(master_, buf, size);
            if (n > 0) {
                got = static_cast<uint32_t>(n);
                return StreamIo::kDone;
            }
            if (n == 0) return StreamIo::kClosed;
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return StreamIo::kDone;
            if (errno == EIO) return StreamIo::kClosed;
            error = static_cast<uint32_t>(errno);
            return StreamIo::kFailed;
        }
    }

    StreamIo Probe(uint32_t&) override { return HungUp(master_) ? StreamIo::kClosed : StreamIo::kDone; }

    StreamIo Write(const uint8_t* data, uint32_t size, uint32_t timeout_ms, uint32_t& wrote,
                   uint32_t& error) override {
        wrote = 0;
        while (wrote < size) {
            HostPollSet poll_set;
            poll_set.Add(Handle(master_), kPollWritable);
            poll_set.Add(Handle(wake_read_), kPollReadable);
            const int ready = poll_set.Wait(static_cast<int>(timeout_ms));
            if (ready == 0) return StreamIo::kDone;
            if (ready < 0) {
                if (errno == EINTR) continue;
                error = static_cast<uint32_t>(errno);
                return StreamIo::kFailed;
            }
            if (poll_set.Revents(1) != 0) return StreamIo::kClosed;
            const ssize_t n = ::write(master_, data + wrote, size - wrote);
            if (n >= 0) {
                wrote += static_cast<uint32_t>(n);
                continue;
            }
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            if (errno == EIO) return StreamIo::kClosed;
            error = static_cast<uint32_t>(errno);
            return StreamIo::kFailed;
        }
        return StreamIo::kDone;
    }

    void Shutdown() override {
        const uint8_t one = 1u;
        while (::write(wake_write_, &one, sizeof one) < 0 && errno == EINTR) {
        }
    }

    std::string PeerName() const override { return path_; }

private:
    int         master_;
    std::string path_;
    int         wake_read_;
    int         wake_write_;
};

class PseudoTerminal final : public HostStreamSource {
public:
    ~PseudoTerminal() override {
        if (holder_ >= 0) ::close(holder_);
        if (master_ >= 0) ::close(master_);
    }

    bool Start(uint32_t& error) override {
        master_ = ::posix_openpt(O_RDWR | O_NOCTTY);
        if (master_ < 0) {
            error = static_cast<uint32_t>(errno);
            return false;
        }
        if (!SetCloseOnExecNonBlocking(master_) || ::grantpt(master_) != 0 || ::unlockpt(master_) != 0) {
            error = static_cast<uint32_t>(errno);
            return false;
        }
        char      name[128] = {};
        const int named     = ::ptsname_r(master_, name, sizeof name);
        if (named != 0) {
            error = static_cast<uint32_t>(named > 0 ? named : errno);
            return false;
        }
        path_   = name;
        holder_ = ::open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
        termios raw{};
        if (holder_ < 0 || ::tcgetattr(holder_, &raw) != 0) {
            error = static_cast<uint32_t>(errno);
            return false;
        }
        ::cfmakeraw(&raw);
        if (::tcsetattr(holder_, TCSANOW, &raw) != 0) {
            error = static_cast<uint32_t>(errno);
            return false;
        }
        return true;
    }

    std::string Address() const override { return path_; }

    StreamWait AcceptPeer(uint32_t, std::unique_ptr<HostStream>& peer, uint32_t& error) override {
        if (HungUp(master_)) return StreamWait::kRetryLater;
        int wake[2] = {-1, -1};
        if (::pipe(wake) == 0 && SetCloseOnExecNonBlocking(wake[0]) && SetCloseOnExecNonBlocking(wake[1])) {
            peer = std::make_unique<PseudoTerminalStream>(master_, path_, wake[0], wake[1]);
            return StreamWait::kReady;
        }
        error = static_cast<uint32_t>(errno);
        if (wake[0] >= 0) ::close(wake[0]);
        if (wake[1] >= 0) ::close(wake[1]);
        return StreamWait::kFailed;
    }

private:
    int         master_ = -1;
    int         holder_ = -1;
    std::string path_;
};

}

bool PseudoTerminalsAvailable() { return true; }

std::unique_ptr<HostStreamSource> NewPseudoTerminal() { return std::make_unique<PseudoTerminal>(); }

}

}
