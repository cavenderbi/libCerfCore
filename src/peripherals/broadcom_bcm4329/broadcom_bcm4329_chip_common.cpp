#include "broadcom_bcm4329_chip_common.h"

#include "broadcom_bcm4329_backplane.h"
#include "broadcom_bcm4329_wifi_part_id.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/hibernation.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint32_t kChipId         = 0x000u;
constexpr uint32_t kCapabilities   = 0x004u;
constexpr uint32_t kChipStatus     = 0x02Cu;
constexpr uint32_t kGpioPullUp     = 0x058u;
constexpr uint32_t kGpioPullDown   = 0x05Cu;
constexpr uint32_t kPmuCapabilities = 0x604u;
constexpr uint32_t kPmuWatchdog     = 0x634u;

constexpr int64_t kLpoHz       = 32768;
constexpr int64_t kNsPerSecond = 1000000000;

constexpr uint32_t kChipIdWord = 0x09934329u;

constexpr uint32_t kCapOneUart        = 0x00000001u;
constexpr uint32_t kCapSerialFlashSt  = 0x00000100u;
constexpr uint32_t kCapOtpSizeStub    = 1u << 19;
constexpr uint32_t kCapPmu            = 0x10000000u;
constexpr uint32_t kCapabilitiesWord  = kCapPmu | kCapOtpSizeStub | kCapSerialFlashSt | kCapOneUart;

constexpr uint32_t kChipStatusStub = 0u;

constexpr uint32_t kPmuRevStub        = 2u;
constexpr uint32_t kPmuResourceCount  = 22u;
constexpr uint32_t kPmuResourceShift  = 8u;
constexpr uint32_t kPmuCapabilitiesWord = (kPmuResourceCount << kPmuResourceShift) | kPmuRevStub;

}

bool BroadcomBcm4329ChipCommon::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329ChipCommon::OnReady() {
    watchdog_ = &emu_.Get<ExternalDeviceClock>().AddTimer([this] { WatchdogExpired(); });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] {
        auto& clock = emu_.Get<ExternalDeviceClock>();
        clock.Disarm(*watchdog_);
        if (!watchdog_armed_) return;
        watchdog_due_ns_ = clock.NowNs() + restored_left_ns_;
        clock.Arm(*watchdog_, restored_left_ns_);
    });
    PowerOnReset();
}

void BroadcomBcm4329ChipCommon::PowerOnReset() {
    gpio_pull_up_   = 0u;
    gpio_pull_down_ = 0u;
    emu_.Get<ExternalDeviceClock>().Disarm(*watchdog_);
    watchdog_armed_ = false;
}

uint32_t BroadcomBcm4329ChipCommon::Read(uint32_t offset) const {
    switch (offset) {
    case kChipId:          return kChipIdWord;
    case kCapabilities:    return kCapabilitiesWord;
    case kChipStatus:      return kChipStatusStub;
    case kPmuCapabilities: return kPmuCapabilitiesWord;
    case kPmuWatchdog:     return WatchdogTicksLeft();
    default:               break;
    }
    Unmodeled("read", offset, 0u);
}

void BroadcomBcm4329ChipCommon::Write(uint32_t offset, uint32_t value) {
    switch (offset) {
    case kGpioPullUp:
        gpio_pull_up_ = value;
        return;
    case kGpioPullDown:
        gpio_pull_down_ = value;
        return;
    case kPmuWatchdog:
        SetWatchdog(value);
        return;
    default:
        break;
    }
    Unmodeled("write", offset, value);
}

void BroadcomBcm4329ChipCommon::SetWatchdog(uint32_t ticks) {
    auto& clock = emu_.Get<ExternalDeviceClock>();
    clock.Disarm(*watchdog_);
    watchdog_armed_ = ticks != 0u;
    if (!watchdog_armed_) return;
    const int64_t delay_ns = (static_cast<int64_t>(ticks) * kNsPerSecond + kLpoHz - 1) / kLpoHz;
    watchdog_due_ns_ = clock.NowNs() + delay_ns;
    clock.Arm(*watchdog_, delay_ns);
}

uint32_t BroadcomBcm4329ChipCommon::WatchdogTicksLeft() const {
    if (!watchdog_armed_) return 0u;
    const int64_t left_ns = std::max<int64_t>(0, watchdog_due_ns_ - emu_.Get<ExternalDeviceClock>().NowNs());
    return static_cast<uint32_t>((left_ns * kLpoHz + kNsPerSecond - 1) / kNsPerSecond);
}

void BroadcomBcm4329ChipCommon::WatchdogExpired() {
    LOG(Periph, "broadcom bcm4329 chipcommon: pmu watchdog reset\n");
    watchdog_armed_ = false;
    emu_.Get<BroadcomBcm4329Backplane>().PowerOnReset();
}

void BroadcomBcm4329ChipCommon::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_cc_gpio_pull_up", gpio_pull_up_);
    w.Write<uint32_t>("bcm4329_cc_gpio_pull_down", gpio_pull_down_);
    w.Write<uint8_t>("bcm4329_cc_pmu_watchdog_armed", watchdog_armed_ ? 1u : 0u);
    const int64_t left_ns =
        watchdog_armed_ ? std::max<int64_t>(0, watchdog_due_ns_ - emu_.Get<ExternalDeviceClock>().NowNs()) : 0;
    w.Write<int64_t>("bcm4329_cc_pmu_watchdog_left_ns", left_ns);
}

void BroadcomBcm4329ChipCommon::RestoreState(StateReader& r) {
    r.Read("bcm4329_cc_gpio_pull_up", gpio_pull_up_);
    r.Read("bcm4329_cc_gpio_pull_down", gpio_pull_down_);
    uint8_t armed = 0u;
    r.Read("bcm4329_cc_pmu_watchdog_armed", armed);
    watchdog_armed_ = armed != 0u;
    r.Read("bcm4329_cc_pmu_watchdog_left_ns", restored_left_ns_);
}

void BroadcomBcm4329ChipCommon::Unmodeled(const char* what, uint32_t offset, uint32_t value) const {
    emu_.Get<Fatal>().Die(
        "broadcom bcm4329 chipcommon: %s of offset 0x%03X (value 0x%08X) is not modeled", what,
        offset, value);
}

REGISTER_SERVICE(BroadcomBcm4329ChipCommon);

}
