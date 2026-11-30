#include "msm8255_uart_dm1_receiver.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>
#include "msm8255_id.h"
#include "msm8255_uart_dm_regs.h"

#include <utility>

namespace cerfcore {

namespace dm = msm8255_uart_dm;

REGISTER_SERVICE(Msm8255UartDm1Receiver);

bool Msm8255UartDm1Receiver::ShouldRegister() { return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255; }

void Msm8255UartDm1Receiver::OnReady() {
    clock_       = &emu_.Get<GuestCycleClock>();
    stale_event_ = clock_->Add([this] { OnStaleDue(); });
    rx_.Attach([this] { OnDue(); }, [this] { OnHostRequest(); }, [this] { OnRate(); });
}

void Msm8255UartDm1Receiver::Attach(ChangeFn on_change, ChangeFn on_idle) {
    on_change_ = std::move(on_change);
    on_idle_   = std::move(on_idle);
}

bool Msm8255UartDm1Receiver::Push(const uint8_t* data, size_t n) { return rx_.Push(data, n); }

void Msm8255UartDm1Receiver::SetTiming(const Timing& timing) {
    bool idle = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (timing == rx_.Current()) return;
        idle = rx_.SetTiming(timing, [this](uint16_t entry) { LandLocked(static_cast<uint8_t>(entry)); });
        ArmStaleLocked();
    }
    on_change_();
    if (idle) on_idle_();
}

void Msm8255UartDm1Receiver::OnDue() {
    bool idle = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        idle = rx_.Settle([this](uint16_t entry) { LandLocked(static_cast<uint8_t>(entry)); });
        ArmStaleLocked();
    }
    on_change_();
    if (idle) on_idle_();
}

void Msm8255UartDm1Receiver::OnHostRequest() {
    bool idle = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        idle = rx_.Intake();
    }
    if (idle) on_idle_();
}

void Msm8255UartDm1Receiver::OnRate() {
    std::lock_guard<std::mutex> lk(mu_);
    rx_.Rescale();
    ArmStaleLocked();
}

void Msm8255UartDm1Receiver::OnStaleDue() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!stale_enabled_ || ended_ || received_ == 0u) return;
        const uint64_t idle = uint64_t{stale_timeout_} * rx_.Current().frame_bits * 2u;
        if (!rx_.Line().Quiet(idle, rx_.Now())) {
            ArmStaleLocked();
            return;
        }
        EndTransferLocked();
        stale_ = true;
    }
    on_change_();
}

void Msm8255UartDm1Receiver::ArmStaleLocked() {
    if (!stale_enabled_ || ended_ || received_ == 0u) {
        clock_->Disarm(stale_event_);
        return;
    }
    const uint64_t idle = uint64_t{stale_timeout_} * rx_.Current().frame_bits * 2u;
    const uint64_t tick = rx_.Line().QuietTick(idle);
    if (tick == UartRxLine::kNever) {
        clock_->Disarm(stale_event_);
        return;
    }
    clock_->Arm(stale_event_, rx_.Line().CycleOfTick(tick));
}

void Msm8255UartDm1Receiver::LandLocked(uint8_t byte) {
    if (!enabled_) return;
    PushCharLocked(byte);
    if (ended_) {
        ++next_received_;
        return;
    }
    ++received_;
    if (transfer_ != 0u && received_ >= transfer_) EndTransferLocked();
}

void Msm8255UartDm1Receiver::PushCharLocked(uint8_t byte) {
    if (count_ >= capacity_) {
        emu_.Get<Fatal>().Die("msm8255 uart1dm: a received character overruns the %u-character rx fifo, and "
                              "the overrun status is not modeled", capacity_);
    }
    fifo_[(head_ + count_) % kRamChars] = byte;
    ++count_;
}

void Msm8255UartDm1Receiver::EndTransferLocked() {
    ended_ = true;
    clock_->Disarm(stale_event_);
    const uint32_t unit = dm_mode_ ? dm::kBurstBytes : 4u;
    while (count_ % unit != 0u) PushCharLocked(0u);
}

void Msm8255UartDm1Receiver::SetEnabled(bool on) {
    std::lock_guard<std::mutex> lk(mu_);
    enabled_ = on;
}

void Msm8255UartDm1Receiver::SetDmMode(bool on) {
    std::lock_guard<std::mutex> lk(mu_);
    dm_mode_ = on;
}

void Msm8255UartDm1Receiver::SetCapacity(uint32_t chars) {
    std::lock_guard<std::mutex> lk(mu_);
    if (count_ > chars) {
        emu_.Get<Fatal>().Die("msm8255 uart1dm: the rx fifo shrinks to %u characters while it holds %u",
                              chars, count_);
    }
    capacity_ = chars;
}

void Msm8255UartDm1Receiver::SetStaleTimeout(uint32_t chars) {
    std::lock_guard<std::mutex> lk(mu_);
    stale_timeout_ = chars;
    ArmStaleLocked();
}

void Msm8255UartDm1Receiver::SetStaleEnabled(bool on) {
    std::lock_guard<std::mutex> lk(mu_);
    stale_enabled_ = on;
    ArmStaleLocked();
}

void Msm8255UartDm1Receiver::ResetStale() {
    std::lock_guard<std::mutex> lk(mu_);
    stale_ = false;
}

void Msm8255UartDm1Receiver::StartTransfer(uint32_t chars) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        transfer_      = chars;
        received_      = next_received_;
        next_received_ = 0u;
        ended_         = false;
        if (transfer_ != 0u && received_ >= transfer_) EndTransferLocked();
        ArmStaleLocked();
    }
    on_change_();
}

void Msm8255UartDm1Receiver::Reset() {
    std::lock_guard<std::mutex> lk(mu_);
    clock_->Disarm(stale_event_);
    head_          = 0u;
    count_         = 0u;
    transfer_      = 0u;
    received_      = 0u;
    next_received_ = 0u;
    ended_         = false;
    stale_         = false;
}

uint32_t Msm8255UartDm1Receiver::Snap() const {
    std::lock_guard<std::mutex> lk(mu_);
    return received_;
}

uint32_t Msm8255UartDm1Receiver::Chars() const {
    std::lock_guard<std::mutex> lk(mu_);
    return count_;
}

uint32_t Msm8255UartDm1Receiver::Capacity() const {
    std::lock_guard<std::mutex> lk(mu_);
    return capacity_;
}

bool Msm8255UartDm1Receiver::Stale() const {
    std::lock_guard<std::mutex> lk(mu_);
    return stale_;
}

uint32_t Msm8255UartDm1Receiver::PopWord() {
    std::lock_guard<std::mutex> lk(mu_);
    if (count_ < 4u) {
        emu_.Get<Fatal>().Die("msm8255 uart1dm: an rx fifo read finds %u characters, and an underflow "
                              "read is not modeled", count_);
    }
    uint32_t word = 0u;
    for (uint32_t i = 0; i < 4u; ++i) {
        word |= uint32_t{fifo_[head_]} << (8u * i);
        head_ = (head_ + 1u) % kRamChars;
    }
    count_ -= 4u;
    return word;
}

void Msm8255UartDm1Receiver::Save(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mu_);
    w.WriteBytes("uartdm1_rx_fifo", fifo_.data(), fifo_.size());
    w.Write<uint32_t>("uartdm1_rx_head", head_);
    w.Write<uint32_t>("uartdm1_rx_count", count_);
    w.Write<uint32_t>("uartdm1_rx_capacity", capacity_);
    w.Write<uint32_t>("uartdm1_rx_transfer", transfer_);
    w.Write<uint32_t>("uartdm1_rx_received", received_);
    w.Write<uint32_t>("uartdm1_rx_next_received", next_received_);
    w.Write<uint32_t>("uartdm1_rx_stale_timeout", stale_timeout_);
    w.Write<bool>("uartdm1_rx_enabled", enabled_);
    w.Write<bool>("uartdm1_rx_dm_mode", dm_mode_);
    w.Write<bool>("uartdm1_rx_ended", ended_);
    w.Write<bool>("uartdm1_rx_stale_enabled", stale_enabled_);
    w.Write<bool>("uartdm1_rx_stale", stale_);
    rx_.Save(w);
}

void Msm8255UartDm1Receiver::Restore(StateReader& r) {
    std::lock_guard<std::mutex> lk(mu_);
    r.ReadBytes("uartdm1_rx_fifo", fifo_.data(), fifo_.size());
    r.Read("uartdm1_rx_head", head_);
    r.Read("uartdm1_rx_count", count_);
    r.Read("uartdm1_rx_capacity", capacity_);
    r.Read("uartdm1_rx_transfer", transfer_);
    r.Read("uartdm1_rx_received", received_);
    r.Read("uartdm1_rx_next_received", next_received_);
    r.Read("uartdm1_rx_stale_timeout", stale_timeout_);
    r.Read("uartdm1_rx_enabled", enabled_);
    r.Read("uartdm1_rx_dm_mode", dm_mode_);
    r.Read("uartdm1_rx_ended", ended_);
    r.Read("uartdm1_rx_stale_enabled", stale_enabled_);
    r.Read("uartdm1_rx_stale", stale_);
    rx_.Restore(r);
}

void Msm8255UartDm1Receiver::PostRestore() {
    std::lock_guard<std::mutex> lk(mu_);
    rx_.Arm();
    ArmStaleLocked();
}

}
