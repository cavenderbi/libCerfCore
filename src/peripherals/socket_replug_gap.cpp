#include "socket_replug_gap.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/state/state_stream.h>
#include "../core/deferred_jobs.h"

#include <algorithm>
#include <utility>

namespace cerfcore {

namespace {

constexpr int64_t kReplugGapNs = 1'500'000'000;

}

SocketReplugGap::SocketReplugGap(CerfEmulator& emu, std::function<void()> closed)
    : emu_(emu), closed_(std::move(closed)) {}

void SocketReplugGap::Open() {
    uint64_t seq = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        open_    = true;
        started_ = false;
        seq      = ++seq_;
    }
    PostStart(seq);
}

bool SocketReplugGap::IsOpen() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return open_;
}

void SocketReplugGap::PostStart(uint64_t seq) {
    emu_.Get<DeferredJobs>().PostToGuestThread([this, seq] { Start(seq); });
}

void SocketReplugGap::Start(uint64_t seq) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!open_ || seq != seq_) return;
        started_     = true;
        armed_seq_   = seq;
        deadline_ns_ = emu_.Get<GuestCycleClock>().NowNs() + kReplugGapNs;
    }
    ArmAtDeadline();
}

void SocketReplugGap::ArmAtDeadline() {
    int64_t deadline = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!open_ || !started_) return;
        deadline = deadline_ns_;
    }
    auto& clock = emu_.Get<GuestCycleClock>();
    clock.Arm(Event(), clock.CycleAtNs(deadline));
}

void SocketReplugGap::Close() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!open_ || !started_ || armed_seq_ != seq_) return;
        open_    = false;
        started_ = false;
    }
    closed_();
}

GuestCycleClock::Event* SocketReplugGap::Event() {
    if (!event_) {
        auto& clock = emu_.Get<GuestCycleClock>();
        event_      = clock.Add([this] { Close(); });
        clock.RegisterRateListener([this] { ArmAtDeadline(); });
    }
    return event_;
}

void SocketReplugGap::Save(StateWriter& w) const {
    const int64_t now = emu_.Get<GuestCycleClock>().NowNs();
    std::lock_guard<std::mutex> lk(mtx_);
    w.Write<uint8_t>("gap_open", open_ ? 1u : 0u);
    w.Write<uint8_t>("gap_started", started_ ? 1u : 0u);
    w.Write<int64_t>("gap_left_ns", started_ ? std::max<int64_t>(deadline_ns_ - now, 0) : 0);
}

void SocketReplugGap::Restore(StateReader& r) {
    uint8_t open = 0, started = 0;
    int64_t left = 0;
    r.Read("gap_open", open);
    r.Read("gap_started", started);
    r.Read("gap_left_ns", left);
    std::lock_guard<std::mutex> lk(mtx_);
    open_      = open != 0u;
    started_   = started != 0u;
    left_ns_   = left;
    armed_seq_ = ++seq_;
}

void SocketReplugGap::PostRestore() {
    uint64_t seq     = 0;
    bool     started = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!open_) {
            emu_.Get<GuestCycleClock>().Disarm(Event());
            return;
        }
        started = started_;
        seq     = seq_;
        if (started) deadline_ns_ = emu_.Get<GuestCycleClock>().NowNs() + left_ns_;
    }
    if (started) ArmAtDeadline();
    else         PostStart(seq);
}

}
