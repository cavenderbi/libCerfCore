#include "national_semiconductor_lm3555.h"

#include "../../core/board_parts.h"
#include "national_semiconductor_lm3555_part_id.h"
#include "national_semiconductor_lm3555_wiring.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/host/machine_object_tree.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint8_t kAddr = 0x30u;

constexpr uint8_t kRegDesignInfo     = 0x00u;
constexpr uint8_t kRegVersion        = 0x01u;
constexpr uint8_t kRegIndicatorTimer = 0x02u;
constexpr uint8_t kRegCurrentSet     = 0x03u;
constexpr uint8_t kRegControl        = 0x04u;
constexpr uint8_t kRegFault          = 0x05u;
constexpr uint8_t kRegBoost          = 0x0Du;
constexpr uint8_t kRegPassword       = 0x0Fu;

constexpr uint8_t kDesignInfo          = 0x31u;
constexpr uint8_t kVersion             = 0x0Cu;
constexpr uint8_t kIndicatorTimerPor   = 0x0Fu;
constexpr uint8_t kCurrentSetPor       = 0x69u;
constexpr uint8_t kControlPor          = 0xB4u;
constexpr uint8_t kFaultPor            = 0x08u;
constexpr uint8_t kBoostCurrentDisable = 0x00u;
constexpr uint8_t kPasswordUnlock      = 0x55u;

constexpr uint8_t kTimerFlashTimeout   = 0x0Fu;
constexpr uint8_t kCurrentDiodeDetect  = 0x08u;
constexpr uint8_t kControlOutputMode   = 0x03u;
constexpr uint8_t kControlStrobe       = 0x04u;
constexpr uint8_t kControlOutputEnable = 0x08u;
constexpr uint8_t kControlTorchEnable  = 0x10u;
constexpr uint8_t kControlStrobeLevel  = 0x20u;
constexpr uint8_t kFaultTimeout        = 0x10u;
constexpr uint8_t kFaultDiodeNumber    = 0x08u;
constexpr uint8_t kFaultIndicator      = 0x04u;

constexpr uint8_t kModeExternalTorch = 0u;
constexpr uint8_t kModeIndicator     = 1u;
constexpr uint8_t kModeAssist        = 2u;

constexpr int64_t  kFlashTimeoutBaseMs = 100;
constexpr int64_t  kFlashTimeoutStepMs = 50;
constexpr int64_t  kNsPerMs            = 1000000;
constexpr uint32_t kTwoLeds            = 2u;

constexpr ObjectRgb kWhite{255, 255, 255};

}

bool NationalSemiconductorLm3555::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::NationalSemiconductorLm3555);
}

void NationalSemiconductorLm3555::OnReady() {
    clock_       = &emu_.Get<GuestCycleClock>();
    flash_event_ = clock_->Add([this] { FlashTimeout(); });
    clock_->RegisterRateListener([this] {
        if (output_.load(std::memory_order_acquire) == Output::kFlash) ArmFlashEnd();
    });
    indicator_timer_ = kIndicatorTimerPor;
    current_set_     = kCurrentSetPor;
    control_         = kControlPor;
    faults_          = 0u;
    two_leds_        = (kFaultPor & kFaultDiodeNumber) != 0u;
    pointer_.Reset(0u, false);
    emu_.Get<MachineObjectTree>().Add(this);
}

bool NationalSemiconductorLm3555::DrivesLeds(Output output) {
    return output == Output::kTorch || output == Output::kAssist || output == Output::kFlash;
}

bool NationalSemiconductorLm3555::MatchesAddress(uint8_t slave_addr) const { return slave_addr == kAddr; }

void NationalSemiconductorLm3555::TxnStart(uint8_t) { pointer_.Start(); }

bool NationalSemiconductorLm3555::TxnWriteByte(uint8_t, uint8_t byte) {
    if (pointer_.Select(byte)) return true;
    if (!pointer_.Selected()) {
        emu_.Get<Fatal>().Die("national semiconductor lm3555: byte 0x%02X with no register address selected", byte);
    }
    const uint8_t reg = static_cast<uint8_t>(pointer_.Register());
    pointer_.Clear();
    WriteRegister(reg, byte);
    return true;
}

uint8_t NationalSemiconductorLm3555::TxnReadByte(uint8_t) {
    pointer_.EndSelect();
    if (!pointer_.Selected()) {
        emu_.Get<Fatal>().Die("national semiconductor lm3555: read with no register address selected");
    }
    const uint8_t reg = static_cast<uint8_t>(pointer_.Register());
    pointer_.Clear();
    return ReadRegister(reg);
}

uint8_t NationalSemiconductorLm3555::ReadRegister(uint8_t reg) {
    switch (reg) {
    case kRegDesignInfo:     return kDesignInfo;
    case kRegVersion:        return kVersion;
    case kRegIndicatorTimer: return indicator_timer_;
    case kRegCurrentSet:     return current_set_;
    case kRegControl:        return control_;
    case kRegFault: {
        const uint8_t value = static_cast<uint8_t>(faults_ | (two_leds_ ? kFaultDiodeNumber : 0u));
        faults_             = 0u;
        if (fault_lock_) {
            fault_lock_ = false;
            Apply(Next());
        }
        return value;
    }
    default: break;
    }
    emu_.Get<Fatal>().Die("national semiconductor lm3555: read of register 0x%02X", reg);
}

void NationalSemiconductorLm3555::WriteRegister(uint8_t reg, uint8_t value) {
    switch (reg) {
    case kRegDesignInfo:
    case kRegVersion:
        return;
    case kRegIndicatorTimer:
        indicator_timer_ = value;
        return;
    case kRegCurrentSet:
        current_set_ = value;
        return;
    case kRegControl:
        control_ = value;
        Apply(Next());
        return;
    case kRegFault:
        two_leds_ = (value & kFaultDiodeNumber) != 0u;
        return;
    case kRegBoost:
        if (value == kBoostCurrentDisable) return;
        break;
    case kRegPassword:
        if (value == kPasswordUnlock) return;
        break;
    default: break;
    }
    emu_.Get<Fatal>().Die("national semiconductor lm3555: write of 0x%02X to register 0x%02X", value, reg);
}

NationalSemiconductorLm3555::Output NationalSemiconductorLm3555::Next() {
    auto&      wiring = emu_.Get<NationalSemiconductorLm3555Wiring>();
    const bool strobe = wiring.StrobeHigh();
    const bool rising = strobe && !strobe_level_;
    strobe_level_     = strobe;
    if (fault_lock_) return Output::kStandby;
    const bool torch = wiring.TorchHigh();
    if ((control_ & kControlOutputEnable) == 0u) return OutputDisabled(torch);
    switch (control_ & kControlOutputMode) {
    case kModeExternalTorch: return torch ? Output::kTorch : Output::kStandby;
    case kModeIndicator:     return Output::kIndicator;
    case kModeAssist:        return Output::kAssist;
    default: break;
    }
    if ((control_ & kControlStrobe) == 0u) return Output::kFlash;
    const Output next = StrobeFlash(strobe, rising);
    return (control_ & kControlOutputEnable) != 0u ? next : OutputDisabled(torch);
}

NationalSemiconductorLm3555::Output NationalSemiconductorLm3555::StrobeFlash(bool strobe, bool rising) {
    const bool level = (control_ & kControlStrobeLevel) != 0u;
    if (output_.load(std::memory_order_acquire) != Output::kFlash) {
        return rising ? Output::kFlash : Output::kStandby;
    }
    if (level && !strobe) control_ = static_cast<uint8_t>(control_ & ~kControlOutputEnable);
    return Output::kFlash;
}

NationalSemiconductorLm3555::Output NationalSemiconductorLm3555::OutputDisabled(bool torch) const {
    const bool ten = (control_ & kControlTorchEnable) != 0u;
    return (control_ & kControlOutputMode) == kModeExternalTorch && ten && torch ? Output::kTorch : Output::kStandby;
}

void NationalSemiconductorLm3555::Apply(Output next) {
    auto&        wiring = emu_.Get<NationalSemiconductorLm3555Wiring>();
    const Output prev   = output_.load(std::memory_order_acquire);
    if (next == Output::kIndicator && prev != Output::kIndicator && !wiring.LightIndicator(true)) {
        faults_ |= kFaultIndicator;
        fault_lock_ = true;
        next        = Output::kStandby;
    }
    if (next == prev) return;
    if (prev == Output::kIndicator) wiring.LightIndicator(false);
    if (!DrivesLeds(prev) && DrivesLeds(next)) DetectDiodes();
    if (next == Output::kFlash) {
        flash_end_ns_ = clock_->NowNs() +
                        (kFlashTimeoutBaseMs + kFlashTimeoutStepMs * (indicator_timer_ & kTimerFlashTimeout)) * kNsPerMs;
        ArmFlashEnd();
    } else if (prev == Output::kFlash) {
        clock_->Disarm(flash_event_);
    }
    output_.store(next, std::memory_order_release);
    LOG(Periph, "national semiconductor lm3555: output %u, control 0x%02X\n", static_cast<unsigned>(next),
        control_);
    Refresh();
}

void NationalSemiconductorLm3555::DetectDiodes() {
    if ((current_set_ & kCurrentDiodeDetect) == 0u) return;
    two_leds_ = emu_.Get<NationalSemiconductorLm3555Wiring>().SeriesLeds() == kTwoLeds;
}

void NationalSemiconductorLm3555::ArmFlashEnd() { clock_->Arm(flash_event_, clock_->CycleAtNs(flash_end_ns_)); }

void NationalSemiconductorLm3555::FlashTimeout() {
    if (output_.load(std::memory_order_acquire) != Output::kFlash) return;
    control_ = static_cast<uint8_t>(control_ & ~kControlOutputEnable);
    faults_ |= kFaultTimeout;
    Apply(Next());
}

void NationalSemiconductorLm3555::InputsChanged() { Apply(Next()); }

LampState NationalSemiconductorLm3555::Lamp() const {
    return LampState{DrivesLeds(output_.load(std::memory_order_acquire)), false, kWhite};
}

void NationalSemiconductorLm3555::SaveState(StateWriter& w) {
    const Output  output    = output_.load(std::memory_order_acquire);
    const int64_t remaining = output == Output::kFlash ? std::max<int64_t>(flash_end_ns_ - clock_->NowNs(), 0) : 0;
    w.Write<uint8_t>("lm3555_indicator_timer", indicator_timer_);
    w.Write<uint8_t>("lm3555_current_set", current_set_);
    w.Write<uint8_t>("lm3555_control", control_);
    w.Write<uint8_t>("lm3555_faults", faults_);
    w.Write<uint8_t>("lm3555_two_leds", two_leds_ ? 1u : 0u);
    w.Write<uint8_t>("lm3555_strobe_level", strobe_level_ ? 1u : 0u);
    w.Write<uint8_t>("lm3555_fault_lock", fault_lock_ ? 1u : 0u);
    w.Write<uint8_t>("lm3555_output", static_cast<uint8_t>(output));
    w.Write<int64_t>("lm3555_flash_remaining_ns", remaining);
    w.Write<uint16_t>("lm3555_address", pointer_.Register());
    w.Write<uint8_t>("lm3555_address_set", pointer_.Selected() ? 1u : 0u);
    w.Write<uint8_t>("lm3555_address_pending", pointer_.Pending() ? 1u : 0u);
}

void NationalSemiconductorLm3555::RestoreState(StateReader& r) {
    uint8_t  two_leds = 0u, strobe_level = 0u, fault_lock = 0u, output = 0u, set = 0u, pending = 0u;
    int64_t  remaining = 0;
    uint16_t address   = 0u;
    r.Read("lm3555_indicator_timer", indicator_timer_);
    r.Read("lm3555_current_set", current_set_);
    r.Read("lm3555_control", control_);
    r.Read("lm3555_faults", faults_);
    r.Read("lm3555_two_leds", two_leds);
    r.Read("lm3555_strobe_level", strobe_level);
    r.Read("lm3555_fault_lock", fault_lock);
    r.Read("lm3555_output", output);
    r.Read("lm3555_flash_remaining_ns", remaining);
    r.Read("lm3555_address", address);
    r.Read("lm3555_address_set", set);
    r.Read("lm3555_address_pending", pending);
    two_leds_     = two_leds != 0u;
    strobe_level_ = strobe_level != 0u;
    fault_lock_   = fault_lock != 0u;
    output_.store(static_cast<Output>(output), std::memory_order_release);
    flash_end_ns_ = clock_->NowNs() + remaining;
    pointer_.Restore(address, set != 0u, pending != 0u);
}

void NationalSemiconductorLm3555::PostRestore() {
    const Output output = output_.load(std::memory_order_acquire);
    if (output == Output::kFlash) {
        ArmFlashEnd();
    } else {
        clock_->Disarm(flash_event_);
    }
    emu_.Get<NationalSemiconductorLm3555Wiring>().LightIndicator(output == Output::kIndicator);
    Refresh();
}

REGISTER_SERVICE(NationalSemiconductorLm3555);

}
