#pragma once

#include "timed_uart_rx_line.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace cerfcore {

class CerfEmulator;
class StateReader;
class StateWriter;

class BaudUartRxLine {
public:
    struct Timing {
        uint32_t baud             = 0u;
        uint32_t bits_before_stop = 0u;
        uint32_t frame_bits       = 0u;

        bool operator==(const Timing&) const = default;
    };

    BaudUartRxLine(CerfEmulator& emu, const char* name) : rx_(emu, name) {}

    void Attach(std::function<void()> on_due, std::function<void()> on_host_request, std::function<void()> on_rate);

    UartRxLine&       Line() { return rx_.Line(); }
    const UartRxLine& Line() const { return rx_.Line(); }
    uint64_t          Now() const { return rx_.Now(); }
    const Timing&     Current() const { return timing_; }
    bool              Push(const uint8_t* data, size_t n) { return rx_.Push(data, n); }

    template <typename Land>
    bool Settle(Land&& land) {
        return rx_.Settle(rx_.Now(), true, land);
    }

    template <typename Land>
    bool SetTiming(const Timing& timing, Land&& land) {
        const uint64_t now  = rx_.Now();
        bool           idle = rx_.Settle(now, true, land);
        const Timing   old  = timing_;
        timing_             = timing;
        if (rx_.Retime(RxTiming(old), RxTiming(timing), now, true)) idle = true;
        return idle;
    }

    bool Intake();
    void Rescale();
    void Arm();
    bool Stop();

    void Save(StateWriter& w) const;
    void Restore(StateReader& r);

private:
    static TimedUartRxLine::Timing RxTiming(const Timing& t);

    TimedUartRxLine rx_;
    Timing          timing_;
};

}
