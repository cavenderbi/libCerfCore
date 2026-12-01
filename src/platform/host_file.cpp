#include <cerfcore/platform/host_file.h>

#include <cerfcore/platform/host_error.h>
#include <cerfcore/platform/host_process.h>

#include <algorithm>

namespace cerfcore {

namespace host_platform {

namespace {

constexpr uint64_t kWritePieceBytes = 0x40000000u;

}

bool HostFile::WriteAll(const void* src, uint64_t length) {
    const auto* bytes = static_cast<const uint8_t*>(src);
    uint64_t    at    = 0;
    while (at < length) {
        const uint32_t piece = static_cast<uint32_t>(std::min(length - at, kWritePieceBytes));
        uint32_t done = 0;
        if (!Write(bytes + at, piece, done)) return false;
        at += done;
    }
    return true;
}

bool ReplaceHostFileContents(const std::string& path, std::string_view bytes, bool write_through,
                             uint32_t& error) {
    const std::string temp = path + "." + std::to_string(CurrentProcessId()) + ".tmp";
    HostFile          file;
    if (!file.Open(temp, FileMode::kWriteNew)) {
        error = LastErrorCode();
        return false;
    }
    bool written = file.WriteAll(bytes.data(), bytes.size());
    error        = written ? 0 : LastErrorCode();
    if (!file.Close() && written) {
        written = false;
        error   = LastErrorCode();
    }
    if (written && ReplaceHostFile(temp, path, write_through)) return true;
    if (written) error = LastErrorCode();
    uint32_t ignored = 0;
    DeleteHostFile(temp, ignored);
    return false;
}

}

}
