#include "chipidea_usb_device.h"

#include "chipidea_usb_core.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <utility>

namespace cerfcore {

namespace {

using Ci = ChipIdeaUsbCore;

constexpr uint32_t kDqhStride  = 0x40u;
constexpr uint32_t kDqhCaps    = 0x00u;
constexpr uint32_t kDqhCurrent = 0x04u;
constexpr uint32_t kDqhNext    = 0x08u;
constexpr uint32_t kDqhToken   = 0x0Cu;
constexpr uint32_t kDqhBuffers = 0x10u;
constexpr uint32_t kDqhSetup   = 0x28u;
constexpr uint32_t kDqhBytes   = 0x30u;

constexpr uint32_t kCapsIos             = 1u << 15;
constexpr uint32_t kCapsMaxPacketShift  = 16u;
constexpr uint32_t kCapsMaxPacketMask   = 0x7FFu;
constexpr uint32_t kCapsZeroLengthOff   = 1u << 29;

constexpr uint32_t kDtdNext        = 0x00u;
constexpr uint32_t kDtdToken       = 0x04u;
constexpr uint32_t kDtdBuffers     = 0x08u;
constexpr uint32_t kDtdBytes       = 0x1Cu;
constexpr uint32_t kDtdPages       = 5u;
constexpr uint32_t kDtdTerminate   = 1u;
constexpr uint32_t kDtdPointerMask = ~0x1Fu;

constexpr uint32_t kTokenTotalShift  = 16u;
constexpr uint32_t kTokenTotalMask   = 0x7FFFu;
constexpr uint32_t kTokenIoc         = 1u << 15;
constexpr uint32_t kTokenActive      = 1u << 7;
constexpr uint32_t kTokenHalted      = 1u << 6;
constexpr uint32_t kTokenBufferError = 1u << 5;

constexpr uint32_t kPageBytes      = 0x1000u;
constexpr uint32_t kPageOffsetMask = kPageBytes - 1u;

constexpr uint32_t kCtrlRxStall   = 1u << 0;
constexpr uint32_t kCtrlRxType    = 3u << 2;
constexpr uint32_t kCtrlRxEnable  = 1u << 7;
constexpr uint32_t kCtrlTxStall   = 1u << 16;
constexpr uint32_t kCtrlTxType    = 3u << 18;
constexpr uint32_t kCtrlTxEnable  = 1u << 23;
constexpr uint32_t kCtrlStalls    = kCtrlRxStall | kCtrlTxStall;
constexpr uint32_t kCtrlEnables   = kCtrlRxEnable | kCtrlTxEnable;

constexpr uint32_t kUsbcmdSetupTripwire = 1u << 13;
constexpr uint32_t kUsbmodeSetupLockoutOff = 1u << 3;

constexpr uint32_t kUsbstsUri = 1u << 6;

constexpr uint32_t kPortscSuspend = 1u << 7;
constexpr uint32_t kPortscReset   = 1u << 8;
constexpr uint32_t kPortscSpeed   = Ci::kPortscHsp | Ci::kPortscPspdMask;

constexpr uint32_t kTxSlotBase = 16u;

}

ChipIdeaUsbDevice::ChipIdeaUsbDevice(CerfEmulator& emu, ChipIdeaUsbCore& core, uint32_t address_reserved,
                                     ChipIdeaUsbDeviceOwner& owner)
    : emu_(emu), core_(core), address_reserved_(address_reserved), owner_(owner) {}

void ChipIdeaUsbDevice::Attach() { mem_ = &emu_.Get<EmulatedMemory>(); }

void ChipIdeaUsbDevice::Reset() { slots_.fill(Slot{}); }

uint32_t ChipIdeaUsbDevice::SlotOf(uint32_t ep, bool in) { return in ? kTxSlotBase + ep : ep; }

uint32_t ChipIdeaUsbDevice::QueueHead(uint32_t slot) const {
    const uint32_t ep  = slot % kTxSlotBase;
    const uint32_t dir = slot >= kTxSlotBase ? 1u : 0u;
    const uint32_t qh  = core_.Reg(Ci::kListAddr) + (ep * 2u + dir) * kDqhStride;
    if (!mem_->CanCopyRange(qh, kDqhBytes, true)) {
        emu_.Get<Fatal>().Die("ChipIdea device: queue head 0x%08X of endpoint slot %u lies outside memory", qh, slot);
    }
    return qh;
}

bool ChipIdeaUsbDevice::Enabled(uint32_t ep, bool in) const {
    if (ep == 0u) return true;
    const uint32_t ctrl = core_.Reg(Ci::kEndptCtrl0 + 4u * ep);
    return (ctrl & (in ? kCtrlTxEnable : kCtrlRxEnable)) != 0u;
}

bool ChipIdeaUsbDevice::Stalled(uint32_t ep, bool in) const {
    return (core_.Reg(Ci::kEndptCtrl0 + 4u * ep) & (in ? kCtrlTxStall : kCtrlRxStall)) != 0u;
}

bool ChipIdeaUsbDevice::Primed(uint32_t slot) const { return (core_.Reg(Ci::kEndptStat) & (1u << slot)) != 0u; }

bool ChipIdeaUsbDevice::Load(uint32_t slot, uint32_t dtd) {
    if (!mem_->CanCopyRange(dtd, kDtdBytes, true)) {
        emu_.Get<Fatal>().Die("ChipIdea device: dTD 0x%08X of endpoint slot %u lies outside memory", dtd, slot);
    }
    const uint32_t token = mem_->ReadWord(dtd + kDtdToken);
    if ((token & kTokenActive) == 0u) {
        Unprime(slot);
        return false;
    }
    const uint32_t qh = QueueHead(slot);
    mem_->WriteWord(qh + kDqhCurrent, dtd);
    mem_->WriteWord(qh + kDqhNext, mem_->ReadWord(dtd + kDtdNext));
    mem_->WriteWord(qh + kDqhToken, token);
    for (uint32_t page = 0; page < kDtdPages; ++page) {
        mem_->WriteWord(qh + kDqhBuffers + 4u * page, mem_->ReadWord(dtd + kDtdBuffers + 4u * page));
    }
    slots_[slot] = Slot{dtd, 0u, false};
    core_.SetBits(Ci::kEndptStat, 1u << slot);
    return true;
}

void ChipIdeaUsbDevice::Unprime(uint32_t slot) {
    slots_[slot] = Slot{};
    core_.ClearBits(Ci::kEndptStat, 1u << slot);
}

void ChipIdeaUsbDevice::WritePrime(uint32_t bits) {
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        if ((bits & (1u << slot)) == 0u || Primed(slot)) continue;
        if (!Enabled(slot % kTxSlotBase, slot >= kTxSlotBase)) continue;
        const uint32_t next = mem_->ReadWord(QueueHead(slot) + kDqhNext);
        if ((next & kDtdTerminate) != 0u) continue;
        Load(slot, next & kDtdPointerMask);
    }
}

void ChipIdeaUsbDevice::WriteFlush(uint32_t bits) {
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        if ((bits & (1u << slot)) != 0u) Unprime(slot);
    }
}

void ChipIdeaUsbDevice::WriteDeviceAddress(uint32_t value) {
    if ((value & address_reserved_) != 0u) {
        emu_.Get<Fatal>().Die("ChipIdea device: DEVICEADDR word 0x%08X sets reserved bits 0x%08X", value,
                              value & address_reserved_);
    }
    core_.Store(Ci::kPeriodicList, value);
}

uint32_t ChipIdeaUsbDevice::Remaining(uint32_t slot) const {
    return (mem_->ReadWord(slots_[slot].dtd + kDtdToken) >> kTokenTotalShift) & kTokenTotalMask;
}

void ChipIdeaUsbDevice::StoreRemaining(uint32_t slot, uint32_t remaining) {
    const uint32_t dtd   = slots_[slot].dtd;
    const uint32_t token = (mem_->ReadWord(dtd + kDtdToken) & ~(kTokenTotalMask << kTokenTotalShift)) |
                           (remaining << kTokenTotalShift);
    mem_->WriteWord(dtd + kDtdToken, token);
    mem_->WriteWord(QueueHead(slot) + kDqhToken, token);
}

void ChipIdeaUsbDevice::Retire(uint32_t slot, uint32_t status) {
    const uint32_t dtd   = slots_[slot].dtd;
    const uint32_t qh    = QueueHead(slot);
    const uint32_t token = (mem_->ReadWord(dtd + kDtdToken) & ~kTokenActive) | status;
    mem_->WriteWord(dtd + kDtdToken, token);
    mem_->WriteWord(qh + kDqhToken, token);
    core_.SetBits(Ci::kEndptComplete, 1u << slot);
    if ((token & kTokenIoc) != 0u) core_.SetBits(Ci::kUsbsts, Ci::kUsbstsUi);
    if (status != 0u) {
        core_.SetBits(Ci::kUsbsts, Ci::kUsbstsUei);
        Unprime(slot);
        return;
    }
    const uint32_t next = mem_->ReadWord(dtd + kDtdNext);
    mem_->WriteWord(qh + kDqhNext, next);
    if ((next & kDtdTerminate) != 0u) {
        Unprime(slot);
        return;
    }
    Load(slot, next & kDtdPointerMask);
}

uint32_t ChipIdeaUsbDevice::BufferAddress(uint32_t slot, uint32_t offset) const {
    const uint32_t dtd   = slots_[slot].dtd;
    const uint32_t page0 = mem_->ReadWord(dtd + kDtdBuffers);
    const uint32_t pos   = (page0 & kPageOffsetMask) + offset;
    const uint32_t index = pos / kPageBytes;
    if (index >= kDtdPages) {
        emu_.Get<Fatal>().Die("ChipIdea device: dTD 0x%08X offset %u runs past its five buffer pages", dtd, offset);
    }
    const uint32_t page = mem_->ReadWord(dtd + kDtdBuffers + 4u * index) & ~kPageOffsetMask;
    return page + (pos & kPageOffsetMask);
}

void ChipIdeaUsbDevice::Transfer(uint32_t slot, uint8_t* to_host, const uint8_t* from_host, uint32_t n) {
    uint32_t done = 0u;
    while (done < n) {
        const uint32_t pa    = BufferAddress(slot, slots_[slot].moved + done);
        const uint32_t chunk = std::min(n - done, kPageBytes - (pa & kPageOffsetMask));
        if (!mem_->CanCopyRange(pa, chunk, from_host != nullptr)) {
            emu_.Get<Fatal>().Die("ChipIdea device: buffer 0x%08X of dTD 0x%08X lies outside memory", pa,
                                  slots_[slot].dtd);
        }
        if (from_host != nullptr) mem_->CopyIn(pa, from_host + done, chunk);
        else                      mem_->CopyOut(pa, to_host + done, chunk);
        done += chunk;
    }
    slots_[slot].moved += n;
}

uint32_t ChipIdeaUsbDevice::MaxPacketLocked(uint32_t ep, bool in) const {
    if (ep >= Ci::kEndpoints) return 0u;
    return (mem_->ReadWord(QueueHead(SlotOf(ep, in)) + kDqhCaps) >> kCapsMaxPacketShift) & kCapsMaxPacketMask;
}

bool ChipIdeaUsbDevice::PullUpLocked() const {
    return core_.DeviceMode() && (core_.Reg(Ci::kUsbcmd) & Ci::kUsbcmdRunStop) != 0u;
}

bool ChipIdeaUsbDevice::HighSpeedLocked() const { return (core_.Reg(Ci::kPortsc) & Ci::kPortscPfsc) == 0u; }

void ChipIdeaUsbDevice::BusResetLocked() {
    if ((core_.Reg(Ci::kPortsc) & kPortscSuspend) != 0u) core_.ClearBits(Ci::kUsbsts, Ci::kUsbstsSli);
    core_.SetBits(Ci::kUsbsts, kUsbstsUri | Ci::kUsbstsPci);
    core_.Store(Ci::kPeriodicList, 0u);
    core_.Store(Ci::kEndptPrime, 0u);
    for (uint32_t slot = 0; slot < kSlots; ++slot) Unprime(slot);
    for (uint32_t ep = 1; ep < Ci::kEndpoints; ++ep) core_.ClearBits(Ci::kEndptCtrl0 + 4u * ep, kCtrlEnables);
    core_.ClearBits(Ci::kPortsc, kPortscSuspend | kPortscReset | kPortscSpeed);
    core_.SetBits(Ci::kPortsc,
                  Ci::kPortscCcs | Ci::kPortscPe | (HighSpeedLocked() ? Ci::kPortscHsp | Ci::kPortscPspdHs : 0u));
}

void ChipIdeaUsbDevice::Detach() {
    core_.ClearBits(Ci::kPortsc, Ci::kPortscCcs | kPortscSuspend | kPortscReset | kPortscSpeed);
}

UsbHandshake ChipIdeaUsbDevice::SetupLocked(uint32_t ep, const uint8_t (&setup)[kSetupBytes]) {
    if (ep >= Ci::kEndpoints || !Enabled(ep, false)) return UsbHandshake::kNoResponse;
    const uint32_t ctrl = core_.Reg(Ci::kEndptCtrl0 + 4u * ep);
    if (ep != 0u && (ctrl & (kCtrlRxType | kCtrlTxType)) != 0u) {
        const uint32_t stalls = ((ctrl & kCtrlRxType) != 0u ? kCtrlRxStall : 0u) |
                                ((ctrl & kCtrlTxType) != 0u ? kCtrlTxStall : 0u);
        core_.SetBits(Ci::kEndptCtrl0 + 4u * ep, stalls);
        return UsbHandshake::kNoResponse;
    }
    const bool lockout = (core_.Reg(Ci::kUsbmode) & kUsbmodeSetupLockoutOff) == 0u &&
                         (core_.Reg(Ci::kEndptSetupStat) & (1u << ep)) != 0u;
    if (lockout) return UsbHandshake::kNoResponse;
    const uint32_t qh = QueueHead(SlotOf(ep, false));
    mem_->CopyIn(qh + kDqhSetup, setup, kSetupBytes);
    Unprime(SlotOf(ep, false));
    Unprime(SlotOf(ep, true));
    core_.ClearBits(Ci::kEndptCtrl0 + 4u * ep, kCtrlStalls);
    core_.ClearBits(Ci::kUsbcmd, kUsbcmdSetupTripwire);
    core_.SetBits(Ci::kEndptSetupStat, 1u << ep);
    if ((mem_->ReadWord(qh + kDqhCaps) & kCapsIos) != 0u) core_.SetBits(Ci::kUsbsts, Ci::kUsbstsUi);
    return UsbHandshake::kAck;
}

UsbHandshake ChipIdeaUsbDevice::InLocked(uint32_t ep, uint8_t* dst, uint32_t max, uint32_t& got) {
    got = 0u;
    if (ep >= Ci::kEndpoints || !Enabled(ep, true)) return UsbHandshake::kNoResponse;
    if (Stalled(ep, true)) return UsbHandshake::kStall;
    const uint32_t slot = SlotOf(ep, true);
    if (!Primed(slot)) return UsbHandshake::kNak;
    const uint32_t mps = MaxPacketLocked(ep, true);
    if (mps == 0u) emu_.Get<Fatal>().Die("ChipIdea device: IN endpoint %u has a zero maximum packet length", ep);
    const uint32_t remaining = Remaining(slot);
    const uint32_t packet    = slots_[slot].zlp_due ? 0u : std::min(remaining, mps);
    if (packet > max) return UsbHandshake::kBabble;
    Transfer(slot, dst, nullptr, packet);
    StoreRemaining(slot, remaining - packet);
    got = packet;
    const bool zlt_off = (mem_->ReadWord(QueueHead(slot) + kDqhCaps) & kCapsZeroLengthOff) != 0u;
    if (slots_[slot].zlp_due || packet < mps || (remaining == packet && zlt_off)) {
        Retire(slot, 0u);
    } else if (remaining == packet) {
        slots_[slot].zlp_due = true;
    }
    return UsbHandshake::kAck;
}

UsbHandshake ChipIdeaUsbDevice::OutLocked(uint32_t ep, const uint8_t* src, uint32_t len) {
    if (ep >= Ci::kEndpoints || !Enabled(ep, false)) return UsbHandshake::kNoResponse;
    if (Stalled(ep, false)) return UsbHandshake::kStall;
    const uint32_t slot = SlotOf(ep, false);
    if (!Primed(slot)) return UsbHandshake::kNak;
    const uint32_t mps       = MaxPacketLocked(ep, false);
    const uint32_t remaining = Remaining(slot);
    if (len > mps || len > remaining) {
        Retire(slot, kTokenHalted | kTokenBufferError);
        return UsbHandshake::kNak;
    }
    Transfer(slot, nullptr, src, len);
    StoreRemaining(slot, remaining - len);
    if (len < mps) {
        core_.SetBits(Ci::kUsbsts, Ci::kUsbstsUi);
        Retire(slot, 0u);
    } else if (remaining == len) {
        Retire(slot, 0u);
    }
    return UsbHandshake::kAck;
}

bool ChipIdeaUsbDevice::PullUp() const {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    return PullUpLocked();
}

bool ChipIdeaUsbDevice::HighSpeed() const {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    return HighSpeedLocked();
}

void ChipIdeaUsbDevice::BusReset() {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    BusResetLocked();
    owner_.DeviceInterruptsChanged();
}

void ChipIdeaUsbDevice::Suspend() {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    if (!PullUpLocked() || (core_.Reg(Ci::kPortsc) & kPortscSuspend) != 0u) return;
    core_.SetBits(Ci::kPortsc, kPortscSuspend);
    core_.SetBits(Ci::kUsbsts, Ci::kUsbstsSli);
    owner_.DeviceInterruptsChanged();
}

UsbHandshake ChipIdeaUsbDevice::Setup(uint32_t ep, const uint8_t (&setup)[kSetupBytes]) {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    const UsbHandshake result = SetupLocked(ep, setup);
    owner_.DeviceInterruptsChanged();
    return result;
}

UsbHandshake ChipIdeaUsbDevice::In(uint32_t ep, uint8_t* dst, uint32_t max, uint32_t& got) {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    const UsbHandshake result = InLocked(ep, dst, max, got);
    owner_.DeviceInterruptsChanged();
    return result;
}

UsbHandshake ChipIdeaUsbDevice::Out(uint32_t ep, const uint8_t* src, uint32_t len) {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    const UsbHandshake result = OutLocked(ep, src, len);
    owner_.DeviceInterruptsChanged();
    return result;
}

uint32_t ChipIdeaUsbDevice::MaxPacket(uint32_t ep, bool in) const {
    std::lock_guard<std::mutex> lk(owner_.DeviceLock());
    return MaxPacketLocked(ep, in);
}

void ChipIdeaUsbDevice::AddChangeListener(std::function<void()> fn) { listeners_.Add(std::move(fn)); }

void ChipIdeaUsbDevice::NotifyChange() { listeners_.Call(); }

void ChipIdeaUsbDevice::SaveState(StateWriter& w) {
    std::array<uint32_t, kSlots> dtd{}, moved{};
    std::array<uint8_t, kSlots>  zlp{};
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        dtd[slot]   = slots_[slot].dtd;
        moved[slot] = slots_[slot].moved;
        zlp[slot]   = slots_[slot].zlp_due ? 1u : 0u;
    }
    w.WriteBytes("usbdev_dtd", dtd.data(), sizeof(dtd));
    w.WriteBytes("usbdev_moved", moved.data(), sizeof(moved));
    w.WriteBytes("usbdev_zlp_due", zlp.data(), sizeof(zlp));
}

void ChipIdeaUsbDevice::RestoreState(StateReader& r) {
    std::array<uint32_t, kSlots> dtd{}, moved{};
    std::array<uint8_t, kSlots>  zlp{};
    r.ReadBytes("usbdev_dtd", dtd.data(), sizeof(dtd));
    r.ReadBytes("usbdev_moved", moved.data(), sizeof(moved));
    r.ReadBytes("usbdev_zlp_due", zlp.data(), sizeof(zlp));
    for (uint32_t slot = 0; slot < kSlots; ++slot) slots_[slot] = Slot{dtd[slot], moved[slot], zlp[slot] != 0u};
}

}
