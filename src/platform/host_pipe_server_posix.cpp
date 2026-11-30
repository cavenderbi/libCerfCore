#include "host_pipe_server.h"

#include "host_listening_stream_source.h"
#include "host_stream_socket.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace cerfcore {

namespace host_platform {

namespace {

bool StaleSocketCleared(const std::string& path, const sockaddr_un& address, uint32_t& error) {
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0) {
        if (errno == ENOENT) return true;
        error = static_cast<uint32_t>(errno);
        return false;
    }
    if (!S_ISSOCK(st.st_mode)) {
        error = static_cast<uint32_t>(EEXIST);
        return false;
    }
    const uintptr_t probe = OpenStreamSocket(AF_UNIX, error);
    if (probe == kNoStreamSocket) return false;
    const auto*      first = reinterpret_cast<const uint8_t*>(&address);
    const StreamWait begun =
        BeginStreamConnect(probe, StreamSocketAddress{AF_UNIX, std::vector<uint8_t>(first, first + sizeof address)}, error);
    CloseStreamSocket(probe);
    if (begun != StreamWait::kFailed || error == static_cast<uint32_t>(EAGAIN)) {
        error = static_cast<uint32_t>(EADDRINUSE);
        return false;
    }
    if (error != static_cast<uint32_t>(ECONNREFUSED)) return false;
    if (::unlink(path.c_str()) != 0) {
        error = static_cast<uint32_t>(errno);
        return false;
    }
    return true;
}

class UnixSocketServer final : public ListeningStreamSource {
public:
    explicit UnixSocketServer(std::string path) : path_(std::move(path)) {}

    ~UnixSocketServer() override {
        if (!bound_) return;
        struct stat st {};
        if (::lstat(path_.c_str(), &st) == 0 && st.st_dev == device_ && st.st_ino == inode_) ::unlink(path_.c_str());
    }

    bool Start(uint32_t& error) override {
        sockaddr_un address{};
        if (path_.empty() || path_.size() >= sizeof address.sun_path) {
            error = static_cast<uint32_t>(ENAMETOOLONG);
            return false;
        }
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, path_.data(), path_.size());
        if (!StaleSocketCleared(path_, address, error)) return false;
        const auto* first = reinterpret_cast<const uint8_t*>(&address);
        if (!Listen(StreamSocketAddress{AF_UNIX, std::vector<uint8_t>(first, first + sizeof address)}, error))
            return false;
        struct stat st {};
        if (::lstat(path_.c_str(), &st) == 0) {
            device_ = st.st_dev;
            inode_  = st.st_ino;
        }
        bound_ = true;
        return true;
    }

    std::string Address() const override { return path_; }

private:
    std::string path_;
    bool        bound_  = false;
    dev_t       device_ = 0;
    ino_t       inode_  = 0;
};

std::string InSocketDir(const std::string& file) {
    const char*       tmp = std::getenv("TMPDIR");
    const std::string dir = tmp != nullptr && tmp[0] != '\0' ? tmp : "/tmp";
    return dir + (dir.back() == '/' ? "" : "/") + file;
}

}

bool PipeServersAvailable() { return true; }

std::string DefaultPipeName(const std::string& stem) { return InSocketDir(stem + ".sock"); }

std::unique_ptr<HostStreamSource> NewPipeServer(const std::string& name) {
    return std::make_unique<UnixSocketServer>(name.rfind('/', 0) == 0 ? name : InSocketDir(name));
}

}

}
