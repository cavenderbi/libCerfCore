#include "host_pipe_server.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cerfcore/platform/wide_text_win32.h>

#include <algorithm>
#include <cstring>

namespace cerfcore {

namespace host_platform {

namespace {

constexpr char  kPipePrefix[] = "\\\\.\\pipe\\";
constexpr DWORD kPipeBuffer   = 4096;

bool PipeGone(DWORD code) {
    return code == ERROR_BROKEN_PIPE || code == ERROR_PIPE_NOT_CONNECTED || code == ERROR_NO_DATA;
}

bool NewManualEvent(HANDLE& event, uint32_t& error) {
    event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (event != nullptr) return true;
    error = GetLastError();
    return false;
}

class NamedPipeStream final : public HostStream {
public:
    NamedPipeStream(HANDLE pipe, std::string name, HANDLE read_event, HANDLE write_event)
        : pipe_(pipe), name_(std::move(name)), read_event_(read_event), write_event_(write_event) {}

    ~NamedPipeStream() override {
        if (read_pending_) {
            CancelIoEx(pipe_, &read_ov_);
            DWORD n = 0;
            GetOverlappedResult(pipe_, &read_ov_, &n, TRUE);
        }
        CloseHandle(read_event_);
        CloseHandle(write_event_);
    }

    StreamWait WaitReadable(uint32_t timeout_ms, uint32_t& error) override {
        if (have_ > taken_ || closed_ || failed_) return StreamWait::kReady;
        if (!read_pending_ && !IssueRead()) return StreamWait::kReady;
        const DWORD waited = WaitForSingleObject(read_event_, timeout_ms);
        if (waited == WAIT_TIMEOUT) return StreamWait::kTimeout;
        if (waited != WAIT_OBJECT_0) {
            error = GetLastError();
            return StreamWait::kFailed;
        }
        CompleteRead();
        return StreamWait::kReady;
    }

    StreamIo Read(uint8_t* buf, uint32_t size, uint32_t& got, uint32_t& error) override {
        got = 0;
        if (have_ > taken_) {
            got = std::min<uint32_t>(size, have_ - taken_);
            std::memcpy(buf, buffer_ + taken_, got);
            taken_ += got;
            return StreamIo::kDone;
        }
        if (closed_) return StreamIo::kClosed;
        if (failed_) {
            error = fail_code_;
            return StreamIo::kFailed;
        }
        return StreamIo::kDone;
    }

    StreamIo Probe(uint32_t& error) override {
        if (read_pending_ && WaitForSingleObject(read_event_, 0) == WAIT_OBJECT_0) CompleteRead();
        if (closed_) return StreamIo::kClosed;
        if (failed_) {
            error = fail_code_;
            return StreamIo::kFailed;
        }
        if (read_pending_) return StreamIo::kDone;
        DWORD available = 0;
        if (PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr)) return StreamIo::kDone;
        const DWORD code = GetLastError();
        if (PipeGone(code)) return StreamIo::kClosed;
        error = code;
        return StreamIo::kFailed;
    }

    StreamIo Write(const uint8_t* data, uint32_t size, uint32_t timeout_ms, uint32_t& wrote,
                   uint32_t& error) override {
        wrote = 0;
        OVERLAPPED ov{};
        ov.hEvent = write_event_;
        ResetEvent(write_event_);
        if (!WriteFile(pipe_, data, size, nullptr, &ov)) {
            const DWORD code = GetLastError();
            if (code != ERROR_IO_PENDING) {
                if (PipeGone(code)) return StreamIo::kClosed;
                error = code;
                return StreamIo::kFailed;
            }
            if (WaitForSingleObject(write_event_, timeout_ms) != WAIT_OBJECT_0) CancelIoEx(pipe_, &ov);
        }
        DWORD n = 0;
        if (!GetOverlappedResult(pipe_, &ov, &n, TRUE)) {
            const DWORD code = GetLastError();
            if (code != ERROR_OPERATION_ABORTED) {
                if (PipeGone(code)) return StreamIo::kClosed;
                error = code;
                return StreamIo::kFailed;
            }
        }
        wrote = n;
        return StreamIo::kDone;
    }

    void Shutdown() override { DisconnectNamedPipe(pipe_); }

    std::string PeerName() const override { return name_; }

private:
    bool IssueRead() {
        read_ov_        = OVERLAPPED{};
        read_ov_.hEvent = read_event_;
        ResetEvent(read_event_);
        if (ReadFile(pipe_, buffer_, sizeof buffer_, nullptr, &read_ov_) || GetLastError() == ERROR_IO_PENDING) {
            read_pending_ = true;
            return true;
        }
        Fail(GetLastError());
        return false;
    }

    void CompleteRead() {
        read_pending_ = false;
        DWORD n       = 0;
        if (!GetOverlappedResult(pipe_, &read_ov_, &n, FALSE)) {
            Fail(GetLastError());
            return;
        }
        have_  = n;
        taken_ = 0;
    }

    void Fail(DWORD code) {
        if (PipeGone(code)) {
            closed_ = true;
            return;
        }
        failed_    = true;
        fail_code_ = code;
    }

    HANDLE      pipe_;
    std::string name_;
    HANDLE      read_event_;
    HANDLE      write_event_;
    OVERLAPPED  read_ov_{};
    bool        read_pending_ = false;
    uint8_t     buffer_[kPipeBuffer];
    uint32_t    have_      = 0;
    uint32_t    taken_     = 0;
    bool        closed_    = false;
    bool        failed_    = false;
    DWORD       fail_code_ = 0;
};

class NamedPipeServer final : public HostStreamSource {
public:
    explicit NamedPipeServer(const std::string& name)
        : path_(name.rfind(kPipePrefix, 0) == 0 ? name : kPipePrefix + name) {}

    ~NamedPipeServer() override {
        if (connect_pending_) {
            CancelIoEx(pipe_, &connect_ov_);
            DWORD n = 0;
            GetOverlappedResult(pipe_, &connect_ov_, &n, TRUE);
        }
        if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
        if (event_ != nullptr) CloseHandle(event_);
    }

    bool Start(uint32_t& error) override {
        if (!NewManualEvent(event_, error)) return false;
        pipe_ = CreateNamedPipeW(Utf8ToWide(path_.c_str()).c_str(),
                                 PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                 kPipeBuffer, kPipeBuffer, 0, nullptr);
        if (pipe_ == INVALID_HANDLE_VALUE) {
            error = GetLastError();
            return false;
        }
        return true;
    }

    std::string Address() const override { return path_; }

    StreamWait AcceptPeer(uint32_t timeout_ms, std::unique_ptr<HostStream>& peer, uint32_t& error) override {
        if (!connect_pending_) {
            connect_ov_        = OVERLAPPED{};
            connect_ov_.hEvent = event_;
            ResetEvent(event_);
            if (!ConnectNamedPipe(pipe_, &connect_ov_)) {
                const DWORD code = GetLastError();
                if (code == ERROR_NO_DATA) {
                    DisconnectNamedPipe(pipe_);
                    return StreamWait::kTimeout;
                }
                if (code != ERROR_PIPE_CONNECTED && code != ERROR_IO_PENDING) {
                    error = code;
                    return StreamWait::kFailed;
                }
                connect_pending_ = code == ERROR_IO_PENDING;
            }
        }
        if (connect_pending_) {
            const DWORD waited = WaitForSingleObject(event_, timeout_ms);
            if (waited == WAIT_TIMEOUT) return StreamWait::kTimeout;
            connect_pending_ = false;
            DWORD n          = 0;
            if (waited != WAIT_OBJECT_0 || !GetOverlappedResult(pipe_, &connect_ov_, &n, FALSE)) {
                error = GetLastError();
                DisconnectNamedPipe(pipe_);
                return StreamWait::kRetryLater;
            }
        }
        HANDLE read_event  = nullptr;
        HANDLE write_event = nullptr;
        if (!NewManualEvent(read_event, error) || !NewManualEvent(write_event, error)) {
            if (read_event != nullptr) CloseHandle(read_event);
            DisconnectNamedPipe(pipe_);
            return StreamWait::kFailed;
        }
        peer = std::make_unique<NamedPipeStream>(pipe_, path_, read_event, write_event);
        return StreamWait::kReady;
    }

private:
    std::string path_;
    HANDLE      pipe_  = INVALID_HANDLE_VALUE;
    HANDLE      event_ = nullptr;
    OVERLAPPED  connect_ov_{};
    bool        connect_pending_ = false;
};

}

bool PipeServersAvailable() { return true; }

std::string DefaultPipeName(const std::string& stem) { return stem; }

std::unique_ptr<HostStreamSource> NewPipeServer(const std::string& name) {
    return std::make_unique<NamedPipeServer>(name);
}

}

}
