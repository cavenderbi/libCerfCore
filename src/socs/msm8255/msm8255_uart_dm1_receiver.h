#pragma once

#include <cerfcore/core/service.h>
#include "../baud_uart_rx_line.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>

namespace cerfcore {

class StateReader;
class StateWriter;

class Msm8255UartDm1Receiver : public Service {
public:
    using Timing   = BaudUartRxLine::Timing;
    using ChangeFn = std::function<void()>;

    static constexpr uint32_t kRamChars = 512u;

    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void Attach(ChangeFn on_change, ChangeFn on_idle);
    bool Push(const uint8_t* data, size_t n);

    void SetTiming(const Timing& timing);
    void SetEnabled(bool on);
    void SetDmMode(bool on);
    void SetCapacity(uint32_t chars);
    void SetStaleTimeout(uint32_t chars);
    void SetStaleEnabled(bool on);
    void ResetStale();
    void StartTransfer(uint32_t chars);
    void Reset();

    uint32_t Snap() const;
    uint32_t Chars() const;
    uint32_t Capacity() const;
    bool     Stale() const;
    uint32_t PopWord();

    void Save(StateWriter& w);
    void Restore(StateReader& r);
    void PostRestore();

private:
    void OnDue();
    void OnHostRequest();
    void OnRate();
    void OnStaleDue();
    void LandLocked(uint8_t byte);
    void EndTransferLocked();
    void PushCharLocked(uint8_t byte);
    void ArmStaleLocked();

    mutable std::mutex mu_;
    ChangeFn           on_change_;
    ChangeFn           on_idle_;
    BaudUartRxLine     rx_{emu_, "UART1DM"};
    GuestCycleClock*        clock_ = nullptr;
    GuestCycleClock::Event* stale_event_ = nullptr;

    std::array<uint8_t, kRamChars>  fifo_{};
    uint32_t head_          = 0u;
    uint32_t count_         = 0u;
    uint32_t capacity_      = 0u;
    uint32_t transfer_      = 0u;
    uint32_t received_      = 0u;
    uint32_t next_received_ = 0u;
    uint32_t stale_timeout_ = 0u;
    bool     enabled_       = false;
    bool     dm_mode_       = false;
    bool     ended_         = false;
    bool     stale_enabled_ = false;
    bool     stale_         = false;
};

}
