#include "msm8255_usb_hs.h"

#include "msm8255_clock_reset.h"
#include "msm8255_id.h"
#include "msm8255_usb_port.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include "../irq_controller.h"
#include "../../core/deferred_jobs.h"
#include "../../peripherals/peripheral_dispatcher.h"
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

#include <utility>

namespace cerfcore {

namespace {

using Ci = ChipIdeaUsbCore;

constexpr uint32_t kUsbHsBase = 0xA3600000u;
constexpr uint32_t kUsbHsSize = 0x00000400u;

constexpr uint32_t kUsbcmdItcMask        = 0x00FF0000u;
constexpr uint32_t kUsbcmdAddTripwire    = 1u << 12;
constexpr uint32_t kUsbcmdSetupTripwire  = 1u << 13;
constexpr uint32_t kUsbcmdAsyncInterrupt = 1u << 29;
constexpr uint32_t kUsbcmdUlpiStop       = 1u << 30;
constexpr uint32_t kUsbcmdStored         = Ci::kUsbcmdRunStop | kUsbcmdItcMask | kUsbcmdAddTripwire |
                                   kUsbcmdSetupTripwire | kUsbcmdAsyncInterrupt | kUsbcmdUlpiStop;

constexpr uint32_t kVicLine = 60u;

constexpr uint32_t kUsbmodeEs = 1u << 2;

constexpr uint32_t kAhbBurst         = 0x090u;
constexpr uint32_t kAhbMode          = 0x098u;
constexpr uint32_t kAhbBurstAccepted = 0x00000007u;
constexpr uint32_t kAhbModeAccepted  = 0x0000000Fu;

constexpr uint32_t kCoreResetClock = 167u;
constexpr uint32_t kPhyResetClock  = 180u;

}

bool Msm8255UsbHs::ShouldRegister() { return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255; }

void Msm8255UsbHs::OnReady() {
    clock_     = &emu_.Get<GuestCycleClock>();
    irq_       = &emu_.Get<IrqController>();
    port_      = &emu_.Get<Msm8255UsbPort>();
    jobs_      = &emu_.Get<DeferredJobs>();
    irq_event_ = clock_->Add([this] {
        std::lock_guard<std::mutex> lk(mtx_);
        RefreshIrq();
    });
    core_.Attach();
    device_.Attach();
    ApplyAttachment();
    PowerOnController();
    phy_.PowerOn();
    clock_reset_ = &emu_.Get<Msm8255ClockReset>();
    clock_reset_->RegisterListener(kCoreResetClock, [this] {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            PowerOnController();
        }
        device_.NotifyChange();
    });
    clock_reset_->RegisterListener(kPhyResetClock, [this] {
        std::lock_guard<std::mutex> lk(mtx_);
        phy_.PowerOn();
    });
    emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            PowerOnController();
            phy_.PowerOn();
        }
        device_.NotifyChange();
    });
    clock_->RegisterRateListener([this] {
        std::lock_guard<std::mutex> lk(mtx_);
        core_.Rescale();
        RefreshIrq();
    });
    port_->AddChangeListener([this] {
        jobs_->PostToGuestThread([this] {
            std::lock_guard<std::mutex> lk(mtx_);
            ApplyAttachment();
            RefreshIrq();
        });
    });
    emu_.Get<PeripheralDispatcher>().Register(this);
}

uint32_t Msm8255UsbHs::MmioBase() const { return kUsbHsBase; }

uint32_t Msm8255UsbHs::MmioSize() const { return kUsbHsSize; }

uint32_t Msm8255UsbHs::ReadWord(uint32_t addr) {
    std::lock_guard<std::mutex> lk(mtx_);
    clock_reset_->RequireReleased(kCoreResetClock, addr);
    const uint32_t off = addr - kUsbHsBase;
    if (ChipIdeaUsbCore::IsEndptCtrl(off)) return core_.Reg(off);
    switch (off) {
    case ChipIdeaUsbCore::kUsbcmd:
    case ChipIdeaUsbCore::kListAddr:
    case ChipIdeaUsbCore::kUsbmode:
    case ChipIdeaUsbCore::kEndptPrime:
    case ChipIdeaUsbCore::kEndptFlush:
    case ChipIdeaUsbCore::kEndptStat:
    case ChipIdeaUsbCore::kEndptSetupStat:
    case ChipIdeaUsbCore::kEndptComplete:
    case ChipIdeaUsbCore::kUsbintr:
    case kAhbBurst:
    case kAhbMode:
        return core_.Reg(off);
    case ChipIdeaUsbCore::kPortsc:
        return core_.Portsc();
    case ChipIdeaUsbCore::kUsbsts:
        return core_.Usbsts();
    case ChipIdeaUsbCore::kOtgsc:
        return core_.Otgsc();
    case ChipIdeaUsbCore::kUlpiViewport: {
        clock_reset_->RequireReleased(kPhyResetClock, addr);
        uint32_t value = 0u;
        if (!core_.ReadViewport(value)) HaltUnsupportedAccess("ReadWord", addr, 0);
        return value;
    }
    default:
        HaltUnsupportedAccess("ReadWord", addr, 0);
    }
}

void Msm8255UsbHs::WriteWord(uint32_t addr, uint32_t value) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        clock_reset_->RequireReleased(kCoreResetClock, addr);
        changed = Write(addr, value);
        RefreshIrq();
    }
    if (changed) device_.NotifyChange();
}

void Msm8255UsbHs::SaveState(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mtx_);
    w.WriteBytes("usbhs_regs", regs_.data(), sizeof(regs_));
    phy_.SaveState(w);
    core_.SaveState(w);
    device_.SaveState(w);
}

void Msm8255UsbHs::RestoreState(StateReader& r) {
    std::lock_guard<std::mutex> lk(mtx_);
    r.ReadBytes("usbhs_regs", regs_.data(), sizeof(regs_));
    phy_.RestoreState(r);
    core_.RestoreState(r);
    device_.RestoreState(r);
}

void Msm8255UsbHs::PostRestore() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        ApplyAttachment();
        RefreshIrq();
    }
    jobs_->PostToGuestThread([this] { device_.NotifyChange(); });
}

bool Msm8255UsbHs::Write(uint32_t addr, uint32_t value) {
    const uint32_t off = addr - kUsbHsBase;
    if (ChipIdeaUsbCore::IsEndptCtrl(off)) {
        core_.WriteEndptCtrl(ChipIdeaUsbCore::EndpointOf(off), value);
        return false;
    }
    switch (off) {
    case ChipIdeaUsbCore::kUsbcmd:
        return WriteUsbcmd(value);
    case ChipIdeaUsbCore::kEndptPrime:
        device_.WritePrime(value);
        return true;
    case ChipIdeaUsbCore::kEndptFlush:
        device_.WriteFlush(value);
        return true;
    case ChipIdeaUsbCore::kEndptComplete:
        core_.ClearOnWrite(off, value);
        return false;
    case ChipIdeaUsbCore::kPeriodicList:
        device_.WriteDeviceAddress(value);
        return false;
    case ChipIdeaUsbCore::kUlpiViewport:
        clock_reset_->RequireReleased(kPhyResetClock, addr);
        if ((core_.Reg(ChipIdeaUsbCore::kUsbcmd) & kUsbcmdUlpiStop) != 0u) {
            emu_.Get<Fatal>().Die("msm8255 usb hs: ULPI viewport word 0x%08X while USBCMD blocks the PHY", value);
        }
        if (!core_.WriteViewport(value)) {
            emu_.Get<Fatal>().Die("msm8255 usb hs: ULPI viewport word 0x%08X names an operation the PHY cannot take",
                                  value);
        }
        return false;
    case ChipIdeaUsbCore::kListAddr:
        core_.WriteListAddr(value);
        return false;
    case ChipIdeaUsbCore::kUsbmode:
        if ((value & ChipIdeaUsbCore::kUsbmodeCm) == ChipIdeaUsbCore::kUsbmodeHost || (value & kUsbmodeEs) != 0u) {
            HaltUnsupportedAccess("WriteWord", addr, value);
        }
        core_.WriteUsbmode(value);
        return true;
    case ChipIdeaUsbCore::kEndptSetupStat:
        core_.ClearOnWrite(off, value);
        return true;
    case ChipIdeaUsbCore::kUsbsts:
        core_.WriteUsbsts(value);
        return false;
    case ChipIdeaUsbCore::kUsbintr:
        regs_[off >> 2] = value;
        return false;
    case ChipIdeaUsbCore::kOtgsc:
        core_.WriteOtgsc(value);
        return false;
    case kAhbBurst:
        if ((value & ~kAhbBurstAccepted) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
        regs_[off >> 2] = value;
        return false;
    case kAhbMode:
        if ((value & ~kAhbModeAccepted) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
        regs_[off >> 2] = value;
        return false;
    case Ci::kPortsc:
        if (core_.WritePortsc(value, nullptr) == ChipIdeaPortscWrite::kRejected) {
            HaltUnsupportedAccess("WriteWord", addr, value);
        }
        return false;
    default:
        HaltUnsupportedAccess("WriteWord", addr, value);
    }
}

void Msm8255UsbHs::PowerOnController() {
    core_.PowerOn();
    device_.Reset();
    regs_[kAhbBurst >> 2] = 0u;
    regs_[kAhbMode >> 2]  = 0u;
    RefreshIrq();
}

void Msm8255UsbHs::ApplyAttachment() {
    if (phy_.SetAttachment(port_->Attachment())) core_.ReceivePhyEvent();
}

void Msm8255UsbHs::RefreshIrq() {
    const bool pending  = (core_.Usbsts() & core_.Reg(ChipIdeaUsbCore::kUsbintr)) != 0u || core_.OtgInterrupt();
    const bool phy_off  = (core_.Reg(ChipIdeaUsbCore::kPortsc) & ChipIdeaUsbCore::kPortscPhcd) != 0u;
    const bool async_on = (core_.Reg(ChipIdeaUsbCore::kUsbcmd) & kUsbcmdAsyncInterrupt) != 0u;
    const bool phy_int  = async_on && core_.OtgEventPending();
    if ((pending && (!phy_off || async_on)) || phy_int) irq_->AssertIrq(kVicLine);
    else                                                 irq_->DeAssertIrq(kVicLine);
    const uint64_t due = core_.NextOtgInterruptCycle();
    if (due == ChipIdeaUsbCore::kNever) clock_->Disarm(irq_event_);
    else                                clock_->Arm(irq_event_, due);
}

bool Msm8255UsbHs::WriteUsbcmd(uint32_t value) {
    const uint32_t now = core_.Reg(ChipIdeaUsbCore::kUsbcmd);
    if ((value & ~(ChipIdeaUsbCore::kUsbcmdReset | kUsbcmdStored)) != (now & ~kUsbcmdStored)) {
        emu_.Get<Fatal>().Die("msm8255 usb hs: USBCMD write 0x%08X over 0x%08X is not modeled", value, now);
    }
    const bool pulled = device_.PullUpLocked();
    core_.WriteUsbcmd(value);
    if (core_.ResetPending()) {
        core_.ControllerReset();
        device_.Reset();
    }
    if (pulled && !device_.PullUpLocked()) device_.Detach();
    return pulled != device_.PullUpLocked();
}

REGISTER_SERVICE(Msm8255UsbHs);

}
