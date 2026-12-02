#pragma once

#include "../execution/guest_cycle_clock.h"

#include <cstdint>
#include <functional>
#include <mutex>

namespace cerfcore {

class CerfEmulator;
class StateReader;
class StateWriter;

class SocketReplugGap {
public:
    SocketReplugGap(CerfEmulator& emu, std::function<void()> closed);

    void Open();
    bool IsOpen() const;

    void Save(StateWriter& w) const;
    void Restore(StateReader& r);
    void PostRestore();

private:
    void                    PostStart(uint64_t seq);
    void                    Start(uint64_t seq);
    void                    ArmAtDeadline();
    void                    Close();
    GuestCycleClock::Event* Event();

    CerfEmulator&           emu_;
    std::function<void()>   closed_;
    mutable std::mutex      mtx_;
    bool                    open_        = false;
    bool                    started_     = false;
    uint64_t                seq_         = 0;
    uint64_t                armed_seq_   = 0;
    int64_t                 deadline_ns_ = 0;
    int64_t                 left_ns_     = 0;
    GuestCycleClock::Event* event_ = nullptr;
};

}
