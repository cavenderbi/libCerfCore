#include "baud_uart_rx_line.h"

#include <cerfcore/state/state_stream.h>

#include <utility>

namespace cerfcore {

void BaudUartRxLine::Attach(std::function<void()> on_due, std::function<void()> on_host_request,
                            std::function<void()> on_rate) {
    rx_.Attach(std::move(on_due), std::move(on_host_request), std::move(on_rate));
}

TimedUartRxLine::Timing BaudUartRxLine::RxTiming(const Timing& t) {
    TimedUartRxLine::Timing timing;
    timing.clocked = t.baud != 0u;
    timing.bit     = GuestCycleClock::Rate{t.baud, 1u};
    timing.frame   = UartRxLine::FirstStopCentre(t.bits_before_stop, t.frame_bits);
    return timing;
}

bool BaudUartRxLine::Intake() { return rx_.Intake(RxTiming(timing_), rx_.Now(), true); }

void BaudUartRxLine::Rescale() { rx_.Rescale(rx_.Now(), true); }

void BaudUartRxLine::Arm() { rx_.Arm(rx_.Now(), true); }

bool BaudUartRxLine::Stop() {
    const bool dropped = !rx_.Line().Idle();
    rx_.Stop();
    timing_ = Timing{};
    return dropped;
}

void BaudUartRxLine::Save(StateWriter& w) const {
    w.Write("rx_baud", timing_.baud);
    w.Write("rx_bits_before_stop", timing_.bits_before_stop);
    w.Write("rx_frame_bits", timing_.frame_bits);
    rx_.Save(w);
}

void BaudUartRxLine::Restore(StateReader& r) {
    r.Read("rx_baud", timing_.baud);
    r.Read("rx_bits_before_stop", timing_.bits_before_stop);
    r.Read("rx_frame_bits", timing_.frame_bits);
    rx_.Restore(r);
}

}
