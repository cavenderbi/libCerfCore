#include "broadcom_bcm4329_sdio_device.h"

#include "broadcom_bcm4329_dongle.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wlan.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr uint32_t kCoreControl      = 0x000u;
constexpr uint32_t kIntStatus        = 0x020u;
constexpr uint32_t kHostIntMask      = 0x024u;
constexpr uint32_t kToSbMailbox      = 0x040u;
constexpr uint32_t kToSbMailboxData  = 0x048u;
constexpr uint32_t kToHostMailboxData = 0x04Cu;

constexpr uint32_t kCisReady             = 1u << 0;
constexpr uint32_t kBackplaneResetEnable = 1u << 1;
constexpr uint32_t kFunction2Ready       = 1u << 2;
constexpr uint32_t kCoreControlModelled  = kCisReady | kBackplaneResetEnable | kFunction2Ready;

constexpr uint32_t kHostMailboxShift = 4u;

}

bool BroadcomBcm4329SdioDevice::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329SdioDevice::OnReady() {
    PowerOnReset();
}

void BroadcomBcm4329SdioDevice::PowerOnReset() {
    core_control_      = kCisReady;
    int_status_        = 0u;
    host_int_mask_     = 0u;
    to_sb_mailbox_data_ = 0u;
    to_host_mailbox_data_ = 0u;
}

bool BroadcomBcm4329SdioDevice::Function2Ready() const {
    return (core_control_ & kFunction2Ready) != 0u;
}

bool BroadcomBcm4329SdioDevice::BackplaneResetOnSdioReset() const {
    return (core_control_ & kBackplaneResetEnable) != 0u;
}

bool BroadcomBcm4329SdioDevice::InterruptToHost() const {
    return (int_status_ & host_int_mask_) != 0u;
}

uint32_t BroadcomBcm4329SdioDevice::HostProtocolWord() const {
    return to_sb_mailbox_data_;
}

void BroadcomBcm4329SdioDevice::SetFunction2Ready(bool ready) {
    core_control_ = ready ? (core_control_ | kFunction2Ready) : (core_control_ & ~kFunction2Ready);
}

void BroadcomBcm4329SdioDevice::PostToHost(uint32_t mailbox_bits, uint32_t data) {
    to_host_mailbox_data_ = data;
    RaiseToHost(mailbox_bits);
}

void BroadcomBcm4329SdioDevice::RaiseToHost(uint32_t mailbox_bits) {
    int_status_ |= mailbox_bits << kHostMailboxShift;
    emu_.Get<BroadcomBcm4329Wlan>().InterruptSourceChanged();
}

uint32_t BroadcomBcm4329SdioDevice::Read(uint32_t offset) const {
    switch (offset) {
    case kCoreControl:       return core_control_;
    case kIntStatus:         return int_status_;
    case kHostIntMask:       return host_int_mask_;
    case kToSbMailboxData:   return to_sb_mailbox_data_;
    case kToHostMailboxData: return to_host_mailbox_data_;
    default:                 break;
    }
    Unmodeled("read", offset, 0u);
}

void BroadcomBcm4329SdioDevice::Write(uint32_t offset, uint32_t value) {
    switch (offset) {
    case kCoreControl:
        if ((value & ~kCoreControlModelled) == 0u) {
            core_control_ = value;
            return;
        }
        break;
    case kIntStatus:
        int_status_ &= ~value;
        emu_.Get<BroadcomBcm4329Wlan>().InterruptSourceChanged();
        return;
    case kHostIntMask:
        host_int_mask_ = value;
        emu_.Get<BroadcomBcm4329Wlan>().InterruptSourceChanged();
        return;
    case kToSbMailbox:
        emu_.Get<BroadcomBcm4329Dongle>().HostMailbox(value);
        return;
    case kToSbMailboxData:
        to_sb_mailbox_data_ = value;
        return;
    default:
        break;
    }
    Unmodeled("write", offset, value);
}

void BroadcomBcm4329SdioDevice::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_sdiod_core_control", core_control_);
    w.Write<uint32_t>("bcm4329_sdiod_int_status", int_status_);
    w.Write<uint32_t>("bcm4329_sdiod_host_int_mask", host_int_mask_);
    w.Write<uint32_t>("bcm4329_sdiod_to_sb_mailbox_data", to_sb_mailbox_data_);
    w.Write<uint32_t>("bcm4329_sdiod_to_host_mailbox_data", to_host_mailbox_data_);
}

void BroadcomBcm4329SdioDevice::RestoreState(StateReader& r) {
    r.Read("bcm4329_sdiod_core_control", core_control_);
    r.Read("bcm4329_sdiod_int_status", int_status_);
    r.Read("bcm4329_sdiod_host_int_mask", host_int_mask_);
    r.Read("bcm4329_sdiod_to_sb_mailbox_data", to_sb_mailbox_data_);
    r.Read("bcm4329_sdiod_to_host_mailbox_data", to_host_mailbox_data_);
}

void BroadcomBcm4329SdioDevice::Unmodeled(const char* what, uint32_t offset, uint32_t value) const {
    emu_.Get<Fatal>().Die(
        "broadcom bcm4329 sdio device core: %s of offset 0x%03X (value 0x%08X) is not modeled",
        what, offset, value);
}

REGISTER_SERVICE(BroadcomBcm4329SdioDevice);

}
