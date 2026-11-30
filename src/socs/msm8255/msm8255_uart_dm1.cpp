#include "msm8255_uart_dm1.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_clock_rates.h"
#include "msm8255_crci_bus.h"
#include "msm8255_id.h"
#include "msm8255_uart_dm_regs.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include "../irq_controller.h"
#include "../../peripherals/peripheral_dispatcher.h"
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

#include <utility>

namespace cerfcore {

namespace {

using namespace msm8255_uart_dm;

constexpr uint32_t kUartDm1Base   = 0xA3300000u;
constexpr uint32_t kUartDmSize    = 0x1000u;
constexpr uint32_t kUartDm1Irq    = 73u;
constexpr uint32_t kUartDm1TxCrci = 8u;
constexpr uint32_t kUartDm1RxCrci = 9u;

uint32_t StaleChars(uint32_t ipr) {
    return (ipr & kIprStaleLsbMask) | ((ipr & kIprStaleMsbMask) >> kIprStaleMsbShift);
}

uint32_t RxCapacity(uint32_t badr) { return (kFifoRamWords - (badr & ~3u)) * 4u; }

}

REGISTER_SERVICE(Msm8255UartDm1);

Msm8255UartDm1::Msm8255UartDm1(CerfEmulator& emu)
    : Peripheral(emu),
      endpoint_timer_(emu, [this] { port_.OnTimer(); }),
      port_(*this, endpoint_timer_, [this] { return ControlLines(); }) {}

bool Msm8255UartDm1::ShouldRegister() {
    return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
}

void Msm8255UartDm1::OnReady() {
    rx_ = &emu_.Get<Msm8255UartDm1Receiver>();
    rx_->Attach([this] { UpdateLines(); }, [this] { port_.NotifyRxDrained(); });
    endpoint_timer_.AttachLineTimer();
    auto& lines = emu_.Get<Msm8255CrciBus>();
    lines.DeclareFifo(kUartDm1TxCrci, kUartDm1Base + kRegFifo, kFifoWindowBytes);
    lines.DeclareFifo(kUartDm1RxCrci, kUartDm1Base + kRegFifo, kFifoWindowBytes);
    ResetState();
    emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) {
        ResetState();
        UpdateLines();
    });
    emu_.Get<Msm8255ClockRates>().AddUart1dmClockListener([this] { LineChanged(); });
    emu_.Get<PeripheralDispatcher>().Register(this);
}

void Msm8255UartDm1::OnShutdown() { port_.OnShutdown(); }

uint32_t Msm8255UartDm1::MmioBase() const { return kUartDm1Base; }

uint32_t Msm8255UartDm1::MmioSize() const { return kUartDmSize; }

uint32_t Msm8255UartDm1::IsrLocked() const {
    uint32_t isr = kIsrTxLev;
    if (rx_->Stale()) isr |= kIsrRxStale;
    if (rx_->Chars() / 4u > rfwr_) isr |= kIsrRxLev;
    if (delta_cts_) isr |= kIsrDeltaCts;
    if ((imr_ & kIsrCurrentCts) != 0u && cts_) isr |= kIsrCurrentCts;
    if (tx_ready_) isr |= kIsrTxReady;
    return isr;
}

uint32_t Msm8255UartDm1::StatusLocked() const {
    uint32_t       sr    = kSrTxReady | kSrTxEmpty;
    const uint32_t chars = rx_->Chars();
    if (chars >= 4u) sr |= kSrRxReady;
    if (chars >= rx_->Capacity()) sr |= kSrRxFull;
    return sr;
}

bool Msm8255UartDm1::RtsLocked() const {
    if ((mr1_ & kMr1RxRdyCtl) == 0u) return rfr_low_;
    const uint32_t level = (mr1_ & kMr1RfrLevel0Mask) | ((mr1_ & kMr1RfrLevel1Mask) >> kMr1RfrLevel1Shift);
    return rx_->Chars() / 4u < level;
}

SerialControlLines Msm8255UartDm1::ControlLines() const {
    std::lock_guard<std::mutex> lk(mu_);
    SerialControlLines lines;
    lines.rts      = RtsLocked();
    lines.in_break = in_break_;
    return lines;
}

uint32_t Msm8255UartDm1::ReadWord(uint32_t addr) {
    const uint32_t off = addr - MmioBase();
    if (off >= kRegFifo && off < kRegFifo + kFifoWindowBytes) {
        const uint32_t word = rx_->PopWord();
        UpdateLines();
        return word;
    }
    std::lock_guard<std::mutex> lk(mu_);
    switch (off) {
    case kRegMr1:      return mr1_;
    case kRegMr2:      return mr2_;
    case kRegCsrSr:    return StatusLocked();
    case kRegCrMisr:   return IsrLocked() & imr_ & ~kIsrCurrentCts;
    case kRegImrIsr:   return IsrLocked();
    case kRegIpr:      return ipr_;
    case kRegTfwr:     return tfwr_;
    case kRegRfwr:     return rfwr_;
    case kRegIrdaSnap: return rx_->Snap();
    case kRegDmen:     return dmen_;
    case kRegBadr:     return badr_;
    default:
        HaltUnsupportedAccess("ReadWord", addr, 0);
    }
}

void Msm8255UartDm1::WriteWord(uint32_t addr, uint32_t value) {
    const uint32_t off = addr - MmioBase();
    if (off >= kRegFifo && off < kRegFifo + kFifoWindowBytes) {
        WriteTxFifo(addr, value);
        return;
    }
    bool line_changed = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        switch (off) {
        case kRegMr1: mr1_ = value; break;
        case kRegMr2:
            if ((value & ~kMr2Mask) != 0u || (value & ~kMr2Modeled & kMr2Mask) != 0u) {
                HaltUnsupportedAccess("WriteWord", addr, value);
            }
            mr2_         = value;
            line_changed = true;
            break;
        case kRegCsrSr:
            if ((value & ~kCsrMask) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
            csr_         = value;
            line_changed = true;
            break;
        case kRegCrMisr: WriteCommandLocked(addr, value); break;
        case kRegImrIsr:
            if ((value & ~kImrMask) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
            imr_ = value;
            break;
        case kRegIpr:
            ipr_ = value;
            rx_->SetStaleTimeout(StaleChars(value));
            break;
        case kRegTfwr: tfwr_ = value & kRamAddressMask; break;
        case kRegRfwr: rfwr_ = value & kRamAddressMask; break;
        case kRegDmrx: break;
        case kRegIrdaSnap:
            if (value != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
            return;
        case kRegDmen:
            if ((value & ~(kDmenTx | kDmenRx)) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
            dmen_ = value;
            rx_->SetDmMode((value & kDmenRx) != 0u);
            break;
        case kRegNcfTx: tx_left_ = value; break;
        case kRegBadr:
            badr_ = value & kRamAddressMask;
            rx_->SetCapacity(RxCapacity(badr_));
            break;
        default:
            HaltUnsupportedAccess("WriteWord", addr, value);
        }
    }
    if (off == kRegDmrx) rx_->StartTransfer(value);
    if (line_changed) LineChanged();
    UpdateLines();
}

void Msm8255UartDm1::WriteCommandLocked(uint32_t addr, uint32_t value) {
    if ((value & ~kCrMask) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
    if ((value & kCrRxEnable) != 0u) rx_->SetEnabled(true);
    if ((value & kCrRxDisable) != 0u) rx_->SetEnabled(false);
    if ((value & kCrTxEnable) != 0u) tx_enabled_ = true;
    if ((value & kCrTxDisable) != 0u) tx_enabled_ = false;
    switch (((value >> 4) & 0xFu) | ((value >> 7) & 0x10u)) {
    case kChanNone:       break;
    case kChanResetRx:    rx_->Reset(); break;
    case kChanResetTx:    tx_left_ = 0u; break;
    case kChanResetError: break;
    case kChanStartBreak: in_break_ = true; break;
    case kChanStopBreak:  in_break_ = false; break;
    case kChanResetCts:   delta_cts_ = false; break;
    case kChanResetStale: rx_->ResetStale(); break;
    case kChanRfrLow:     rfr_low_ = true; break;
    case kChanRfrHigh:    rfr_low_ = false; break;
    default:
        HaltUnsupportedAccess("WriteWord", addr, value);
    }
    switch ((value >> 8) & 0x7u) {
    case kGenNone:
    case kGenProtectionEnable:
    case kGenProtectionDisable:
        break;
    case kGenClearTxReady: tx_ready_ = false; break;
    case kGenStaleEnable:  rx_->SetStaleEnabled(true); break;
    case kGenStaleDisable: rx_->SetStaleEnabled(false); break;
    default:
        HaltUnsupportedAccess("WriteWord", addr, value);
    }
}

void Msm8255UartDm1::WriteTxFifo(uint32_t addr, uint32_t value) {
    uint8_t  bytes[4];
    uint32_t count = 0u;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!tx_enabled_) HaltUnsupportedAccess("WriteWord", addr, value);
        if (tx_left_ == 0u) {
            if ((dmen_ & kDmenTx) == 0u) HaltUnsupportedAccess("WriteWord", addr, value);
            return;
        }
        if ((mr1_ & kMr1CtsCtl) != 0u && !cts_) {
            emu_.Get<Fatal>().Die("msm8255 uart1dm: transmit word 0x%08X waits on a deasserted CTS, and "
                                  "flow-controlled transmit is not modeled", value);
        }
        count = tx_left_ < 4u ? tx_left_ : 4u;
        for (uint32_t i = 0; i < count; ++i) bytes[i] = static_cast<uint8_t>(value >> (8u * i));
        tx_left_ -= count;
        if (tx_left_ == 0u) tx_ready_ = true;
    }
    if (!port_.DeliverTx(bytes, count, true)) {
        emu_.Get<Fatal>().Die("msm8255 uart1dm: transmits word 0x%08X with no line partner attached", value);
    }
    UpdateLines();
}

void Msm8255UartDm1::UpdateLines() {
    bool irq;
    bool tx_request;
    bool rx_request;
    {
        std::lock_guard<std::mutex> lk(mu_);
        irq        = (IsrLocked() & imr_ & ~kIsrCurrentCts) != 0u;
        tx_request = (dmen_ & kDmenTx) != 0u && tx_left_ != 0u;
        rx_request = (dmen_ & kDmenRx) != 0u && rx_->Chars() >= kBurstBytes;
    }
    auto& vic = emu_.Get<IrqController>();
    if (irq) {
        vic.AssertIrq(kUartDm1Irq);
    } else {
        vic.DeAssertIrq(kUartDm1Irq);
    }
    auto& lines = emu_.Get<Msm8255CrciBus>();
    if (tx_request) {
        lines.Assert(kUartDm1TxCrci);
    } else {
        lines.Deassert(kUartDm1TxCrci);
    }
    if (rx_request) {
        lines.Assert(kUartDm1RxCrci);
    } else {
        lines.Deassert(kUartDm1RxCrci);
    }
    port_.NotifyControlLines();
}

Msm8255UartDm1::Line Msm8255UartDm1::LineLocked() const {
    Line line;
    if ((csr_ >> 4) != (csr_ & 0xFu)) return line;
    const uint32_t stop = (mr2_ >> kMr2StopShift) & 3u;
    if (stop != kMr2StopOne && stop != kMr2StopTwo) return line;
    const uint32_t clock_hz = emu_.Get<Msm8255ClockRates>().GrantedClockHz(kMsm8255Uart1dmClock);
    LineConfig& cfg = line.config;
    cfg.baud        = clock_hz / (kSamplesPerBit * kCsrDivisors[csr_ & 0xFu]);
    cfg.data_bits   = static_cast<uint8_t>(5u + ((mr2_ >> kMr2BitsShift) & 3u));
    cfg.stop        = stop == kMr2StopTwo ? LineConfig::Stop::Two : LineConfig::Stop::One;
    switch (mr2_ & 3u) {
    case kMr2ParityNone: cfg.parity = LineConfig::Parity::None; break;
    case kMr2ParityEven: cfg.parity = LineConfig::Parity::Even; break;
    case kMr2ParityOdd:  cfg.parity = LineConfig::Parity::Odd; break;
    default:             cfg.parity = LineConfig::Parity::Space; break;
    }
    line.bits_before_stop = 1u + cfg.data_bits + (cfg.parity == LineConfig::Parity::None ? 0u : 1u);
    line.frame_bits       = line.bits_before_stop + (stop == kMr2StopTwo ? 2u : 1u);
    line.valid            = true;
    return line;
}

void Msm8255UartDm1::LineChanged() {
    Line line;
    {
        std::lock_guard<std::mutex> lk(mu_);
        line = LineLocked();
    }
    Msm8255UartDm1Receiver::Timing timing;
    if (line.valid) timing = {line.config.baud, line.bits_before_stop, line.frame_bits};
    rx_->SetTiming(timing);
    if (line.valid) port_.NotifyLineConfig(line.config);
}

void Msm8255UartDm1::PushRx(const uint8_t* data, size_t n) {
    if (!rx_->Push(data, n)) {
        emu_.Get<Fatal>().Die("msm8255 uart1dm: the receive line refuses %zu bytes from the line partner", n);
    }
}

bool Msm8255UartDm1::RxEmpty() const { return rx_->Chars() == 0u; }

void Msm8255UartDm1::SetRxDrainCallback(RxDrainFn cb) { port_.SetRxDrainCallback(std::move(cb)); }

void Msm8255UartDm1::SetModemInputs(bool cts, bool dsr, bool ri, bool dcd) {
    (void)dsr;
    (void)ri;
    (void)dcd;
    const bool in_reset = emu_.Get<GuestCpuReset>().Delivering();
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (cts != cts_ && !in_reset) delta_cts_ = true;
        cts_ = cts;
    }
    UpdateLines();
}

SerialLine::LineConfig Msm8255UartDm1::GetLineConfig() const {
    Line line;
    uint32_t csr;
    uint32_t mr2;
    {
        std::lock_guard<std::mutex> lk(mu_);
        line = LineLocked();
        csr  = csr_;
        mr2  = mr2_;
    }
    if (!line.valid) {
        emu_.Get<Fatal>().Die("msm8255 uart1dm: csr 0x%02X with mr2 0x%03X selects a line that is not modeled",
                              csr, mr2);
    }
    return line.config;
}

void Msm8255UartDm1::SetLineConfigCallback(LineConfigFn cb) { port_.SetLineConfigCallback(std::move(cb)); }

void Msm8255UartDm1::SetEndpoint(SerialEndpoint* ep) { port_.SetEndpoint(ep); }

void Msm8255UartDm1::ArmEndpointTimer(int64_t delay_ns) { port_.ArmTimer(delay_ns); }

void Msm8255UartDm1::DisarmEndpointTimer() { port_.DisarmTimer(); }

void Msm8255UartDm1::SaveState(StateWriter& w) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        w.Write<uint32_t>("uartdm1_mr1", mr1_);
        w.Write<uint32_t>("uartdm1_mr2", mr2_);
        w.Write<uint32_t>("uartdm1_csr", csr_);
        w.Write<uint32_t>("uartdm1_imr", imr_);
        w.Write<uint32_t>("uartdm1_ipr", ipr_);
        w.Write<uint32_t>("uartdm1_tfwr", tfwr_);
        w.Write<uint32_t>("uartdm1_rfwr", rfwr_);
        w.Write<uint32_t>("uartdm1_dmen", dmen_);
        w.Write<uint32_t>("uartdm1_tx_left", tx_left_);
        w.Write<uint32_t>("uartdm1_badr", badr_);
        w.Write<bool>("uartdm1_tx_enabled", tx_enabled_);
        w.Write<bool>("uartdm1_tx_ready", tx_ready_);
        w.Write<bool>("uartdm1_rfr_low", rfr_low_);
        w.Write<bool>("uartdm1_in_break", in_break_);
        w.Write<bool>("uartdm1_cts", cts_);
        w.Write<bool>("uartdm1_delta_cts", delta_cts_);
    }
    rx_->Save(w);
    endpoint_timer_.SaveLineTimer(w, "uartdm1_endpoint_timer");
    port_.SaveEndpointState(w);
}

void Msm8255UartDm1::RestoreState(StateReader& r) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        r.Read("uartdm1_mr1", mr1_);
        r.Read("uartdm1_mr2", mr2_);
        r.Read("uartdm1_csr", csr_);
        r.Read("uartdm1_imr", imr_);
        r.Read("uartdm1_ipr", ipr_);
        r.Read("uartdm1_tfwr", tfwr_);
        r.Read("uartdm1_rfwr", rfwr_);
        r.Read("uartdm1_dmen", dmen_);
        r.Read("uartdm1_tx_left", tx_left_);
        r.Read("uartdm1_badr", badr_);
        r.Read("uartdm1_tx_enabled", tx_enabled_);
        r.Read("uartdm1_tx_ready", tx_ready_);
        r.Read("uartdm1_rfr_low", rfr_low_);
        r.Read("uartdm1_in_break", in_break_);
        r.Read("uartdm1_cts", cts_);
        r.Read("uartdm1_delta_cts", delta_cts_);
    }
    rx_->Restore(r);
    endpoint_timer_.RestoreLineTimer(r, "uartdm1_endpoint_timer");
    port_.RestoreEndpointState(r);
}

void Msm8255UartDm1::PostRestore() {
    endpoint_timer_.ResumeLineTimer();
    rx_->PostRestore();
    UpdateLines();
    port_.PostRestore();
}

void Msm8255UartDm1::ResetState() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        mr1_        = 0u;
        mr2_        = 0u;
        csr_        = 0u;
        imr_        = 0u;
        ipr_        = 0u;
        tfwr_       = 0u;
        rfwr_       = 0u;
        dmen_       = 0u;
        tx_left_    = 0u;
        badr_       = kBadrReset;
        tx_enabled_ = false;
        tx_ready_   = false;
        rfr_low_    = false;
        in_break_   = false;
        delta_cts_  = false;
        rx_->Reset();
        rx_->SetCapacity(RxCapacity(kBadrReset));
        rx_->SetDmMode(false);
        rx_->SetEnabled(false);
        rx_->SetStaleEnabled(false);
        rx_->SetStaleTimeout(0u);
    }
    rx_->SetTiming(Msm8255UartDm1Receiver::Timing{});
}

}
