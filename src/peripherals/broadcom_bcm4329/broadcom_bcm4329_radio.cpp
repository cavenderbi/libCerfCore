#include "broadcom_bcm4329_radio.h"

#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_events.h"
#include "broadcom_bcm4329_wl_scan.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/hibernation.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr uint32_t kMpcDisable         = 1u << 2;
constexpr uint8_t  kAttachMpcDelay     = 2u;
constexpr uint8_t  kMpcDelayAfterWake  = 1u;
constexpr int64_t  kWatchdogNs         = 1000000000;
constexpr int32_t  kBcmeNoClk          = -11;

}

REGISTER_SERVICE(BroadcomBcm4329Radio);

bool BroadcomBcm4329Radio::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329Radio::OnReady() {
    clock_    = &emu_.Get<GuestCycleClock>();
    watchdog_ = clock_->Add([this] { Watchdog(); });
    clock_->RegisterRateListener([this] {
        if (up_) ArmWatchdog();
    });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] {
        clock_->Disarm(watchdog_);
        if (!up_) return;
        next_tick_ns_ = clock_->NowNs() + restored_left_ns_;
        ArmWatchdog();
    });
}

void BroadcomBcm4329Radio::Reset() {
    clock_->Disarm(watchdog_);
    disabled_        = 0u;
    mpc_delay_       = kAttachMpcDelay;
    mpc_delay_count_ = kAttachMpcDelay;
    up_              = false;
    mpc_             = true;
    monitor_         = false;
    associated_      = false;
}

void BroadcomBcm4329Radio::Stop() {
    clock_->Disarm(watchdog_);
    up_ = false;
}

void BroadcomBcm4329Radio::Up() {
    if (up_) return;
    up_           = true;
    next_tick_ns_ = clock_->NowNs() + kWatchdogNs;
    ArmWatchdog();
}

uint32_t BroadcomBcm4329Radio::Disabled() const {
    return disabled_;
}

int32_t BroadcomBcm4329Radio::Disassociate() const {
    return (disabled_ & kMpcDisable) != 0u ? 0 : kBcmeNoClk;
}

bool BroadcomBcm4329Radio::Monitor() const {
    return monitor_;
}

void BroadcomBcm4329Radio::SetMonitor(bool monitor) {
    monitor_ = monitor;
    MpcUpdate(false);
}

bool BroadcomBcm4329Radio::Mpc() const {
    return mpc_;
}

void BroadcomBcm4329Radio::SetMpc(bool mpc) {
    mpc_ = mpc;
    MpcUpdate(false);
}

void BroadcomBcm4329Radio::Hold() {
    MpcUpdate(true);
}

void BroadcomBcm4329Radio::Release() {
    MpcUpdate(false);
}

bool BroadcomBcm4329Radio::IsUp() const {
    return up_;
}

void BroadcomBcm4329Radio::SetAssociated(bool associated) {
    associated_ = associated;
    MpcUpdate(false);
}

void BroadcomBcm4329Radio::AddWatchdogListener(CallbackList<>::Callback listener) {
    watchdog_listeners_.Add(std::move(listener));
}

void BroadcomBcm4329Radio::Watchdog() {
    if (mpc_delay_ != 0u && --mpc_delay_ == 0u) {
        disabled_ |= kMpcDisable;
        LOG(Periph, "broadcom bcm4329 radio: off by minimum power consumption\n");
    }
    MpcUpdate(false);
    if (disabled_ == 0u) {
        if (associated_) emu_.Get<BroadcomBcm4329WlEvents>().Post({.type = BroadcomBcm4329WlEvents::kNdisLink});
        watchdog_listeners_.Call();
    }
    next_tick_ns_ += kWatchdogNs;
    ArmWatchdog();
}

void BroadcomBcm4329Radio::MpcUpdate(bool held) {
    if (!mpc_) {
        disabled_ &= ~kMpcDisable;
        return;
    }
    const bool allowed = MpcAllowed(held);
    if ((disabled_ & kMpcDisable) == 0u) {
        if (allowed) mpc_delay_ = mpc_delay_count_;
        return;
    }
    if (allowed) return;
    disabled_ &= ~kMpcDisable;
    mpc_delay_count_ = kMpcDelayAfterWake;
    LOG(Periph, "broadcom bcm4329 radio: on\n");
}

bool BroadcomBcm4329Radio::MpcAllowed(bool held) const {
    return !held && !monitor_ && !associated_ && !emu_.Get<BroadcomBcm4329WlScan>().Scanning() && mpc_delay_ == 0u;
}

void BroadcomBcm4329Radio::ArmWatchdog() {
    clock_->Arm(watchdog_, clock_->CycleAtNs(next_tick_ns_));
}

void BroadcomBcm4329Radio::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_radio_disabled", disabled_);
    w.Write<uint8_t>("bcm4329_radio_mpc_delay", mpc_delay_);
    w.Write<uint8_t>("bcm4329_radio_mpc_delay_count", mpc_delay_count_);
    w.Write<uint8_t>("bcm4329_radio_up", up_ ? 1u : 0u);
    w.Write<uint8_t>("bcm4329_radio_mpc", mpc_ ? 1u : 0u);
    w.Write<uint8_t>("bcm4329_radio_monitor", monitor_ ? 1u : 0u);
    w.Write<uint8_t>("bcm4329_radio_associated", associated_ ? 1u : 0u);
    w.Write<int64_t>("bcm4329_radio_watchdog_left_ns", up_ ? next_tick_ns_ - clock_->NowNs() : 0);
}

void BroadcomBcm4329Radio::RestoreState(StateReader& r) {
    r.Read("bcm4329_radio_disabled", disabled_);
    r.Read("bcm4329_radio_mpc_delay", mpc_delay_);
    r.Read("bcm4329_radio_mpc_delay_count", mpc_delay_count_);
    uint8_t up = 0u;
    r.Read("bcm4329_radio_up", up);
    up_ = up != 0u;
    uint8_t mpc = 0u;
    r.Read("bcm4329_radio_mpc", mpc);
    mpc_ = mpc != 0u;
    uint8_t monitor = 0u;
    r.Read("bcm4329_radio_monitor", monitor);
    monitor_ = monitor != 0u;
    uint8_t associated = 0u;
    r.Read("bcm4329_radio_associated", associated);
    associated_ = associated != 0u;
    r.Read("bcm4329_radio_watchdog_left_ns", restored_left_ns_);
}

}
