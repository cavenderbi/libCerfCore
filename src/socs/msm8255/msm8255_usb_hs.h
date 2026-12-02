#pragma once

#include <cerfcore/peripherals/peripheral_base.h>

#include "msm8255_usb_phy.h"
#include "../chipidea_usb_core.h"
#include "../chipidea_usb_device.h"
#include "../../execution/guest_cycle_clock.h"

#include <array>
#include <cstdint>
#include <mutex>

namespace cerfcore {

class DeferredJobs;
class IrqController;
class Msm8255ClockReset;
class Msm8255UsbPort;

class Msm8255UsbHs : public Peripheral, private ChipIdeaUsbDeviceOwner {
public:
    using Peripheral::Peripheral;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t MmioBase() const override;
    uint32_t MmioSize() const override;
    uint32_t ReadWord(uint32_t addr) override;
    void     WriteWord(uint32_t addr, uint32_t value) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;
    void PostRestore() override;

    UsbDevicePort& DevicePort() { return device_; }

private:
    static constexpr uint32_t kDeviceAddressReserved = 0x00FFFFFFu;

    bool Write(uint32_t addr, uint32_t value);
    void PowerOnController();
    void ApplyAttachment();
    void RefreshIrq();
    bool WriteUsbcmd(uint32_t value);

    std::mutex& DeviceLock() const override { return mtx_; }
    void        DeviceInterruptsChanged() override { RefreshIrq(); }

    mutable std::mutex                                      mtx_;
    std::array<uint32_t, ChipIdeaUsbCore::kBlockBytes / 4u> regs_{};
    Msm8255UsbPhy                                           phy_;
    ChipIdeaUsbCore                                         core_{emu_, regs_.data(), kOtgCore, &phy_};
    ChipIdeaUsbDevice                                       device_{emu_, core_, kDeviceAddressReserved, *this};
    Msm8255ClockReset*                                      clock_reset_ = nullptr;
    GuestCycleClock*                                        clock_       = nullptr;
    GuestCycleClock::Event*                                 irq_event_   = nullptr;
    IrqController*                                          irq_         = nullptr;
    Msm8255UsbPort*                                         port_        = nullptr;
    DeferredJobs*                                           jobs_        = nullptr;

    static constexpr ChipIdeaUsbCoreKind kOtgCore{0x00080000u, 0u, false, {}};
};

}
