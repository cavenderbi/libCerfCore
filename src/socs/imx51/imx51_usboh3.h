#pragma once

#include <cerfcore/peripherals/peripheral_base.h>
#include "../../peripherals/usb/usb_host_port.h"
#include "../../execution/guest_cycle_clock.h"
#include "../chipidea_usb_core.h"
#include "../chipidea_usb_device.h"
#include "../freescale_usb_frame_index.h"

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <vector>

namespace cerfcore {

class DeferredJobs;
class Imx51UsbTransceiverClocks;
class UlpiPhy;
enum class FreescaleLowPowerMode : uint8_t;

class Imx51Usboh3 : public Peripheral, public UsbHostPortHost, private ChipIdeaUsbDeviceOwner {
public:
    using Peripheral::Peripheral;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t MmioBase() const override;
    uint32_t MmioSize() const override;

    uint8_t  ReadByte(uint32_t addr) override;
    uint16_t ReadHalf(uint32_t addr) override;
    uint32_t ReadWord(uint32_t addr) override;
    void     WriteWord(uint32_t addr, uint32_t value) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;
    void PostRestore() override;

    UsbDevicePort& DevicePort() { return device_; }
    UsbHostPort&   OtgHostRootPort() { return otg_host_root_port_; }
    std::unique_lock<std::mutex> LockHostPort() { return std::unique_lock(async_schedule_mtx_); }

    void OnPortConnectChanged(int port_index) override;

private:
    static constexpr uint32_t kSize        = 0x00004000u;   /* AIPS 16 KB slot */
    static constexpr uint32_t kCoreSpan    = 0x00000200u;   /* per-core EHCI block */
    static constexpr uint32_t kNonCore     = 0x00000800u;   /* control block start */
    static constexpr uint32_t kCores       = kNonCore / kCoreSpan;
    static constexpr uint32_t kCoreWords   = kCoreSpan / 4u;
    static constexpr uint32_t kDeviceAddressReserved = 0x01FFFFFFu;

    static ChipIdeaUsbCoreKind CoreKind(uint32_t core);

    void     ResetController();
    void     ResetCore(uint32_t core);
    void     RefreshTransceiverClocks(FreescaleLowPowerMode mode);
    bool     Core0IsDevice() const;
    uint32_t ReadLocked(uint32_t off);
    bool     WriteLocked(uint32_t off, uint32_t value);
    std::optional<bool> WriteDeviceRegister(uint32_t coff, uint32_t value);
    std::mutex& DeviceLock() const override { return async_schedule_mtx_; }
    void        DeviceInterruptsChanged() override { RefreshDeviceIrq(); }
    void     WriteCoreFrameReg(uint32_t off, uint32_t value);
    void     RefreshDeviceIrq();
    void     ApplyFrameRole(uint32_t core);
    void     ArmFrameIrq();
    void     OnFrameIrqEvent();

    void WritePortsc(uint32_t core, uint32_t value);
    void ExecuteAsyncSchedule();
    void ExecutePeriodicSchedule();
    bool ExecuteQueueHead(uint32_t qh_addr);
    bool ExecuteQtd(uint32_t qtd_addr, UsbDevice* dev, uint32_t endpt);
    void UpdateScheduleTimer();
    void OnScheduleTimer();
    void OnCpuRateChanged();
    void ArmNextFrame();

    Imx51UsbTransceiverClocks* transceiver_clocks_ = nullptr;
    DeferredJobs*              jobs_               = nullptr;

    UsbHostPort otg_host_root_port_{*this, 0};

    std::array<uint32_t, kSize / 4> regs_{};
    std::array<UlpiPhy*, kCores> phys_{};
    std::array<ChipIdeaUsbCore, kCores> cores_{
        ChipIdeaUsbCore(emu_, &regs_[0u * kCoreWords], CoreKind(0u), nullptr),
        ChipIdeaUsbCore(emu_, &regs_[1u * kCoreWords], CoreKind(1u), nullptr),
        ChipIdeaUsbCore(emu_, &regs_[2u * kCoreWords], CoreKind(2u), nullptr),
        ChipIdeaUsbCore(emu_, &regs_[3u * kCoreWords], CoreKind(3u), nullptr)};
    ChipIdeaUsbDevice  device_{emu_, cores_[0], kDeviceAddressReserved, *this};

    mutable std::mutex      async_schedule_mtx_;
    GuestCycleClock*        clock_ = nullptr;
    GuestCycleClock::Event* frame_event_ = nullptr;
    GuestCycleClock::Event* irq_event_   = nullptr;
    FreescaleUsbFrameIndex  frame_index_{emu_};
    bool                    frames_running_ = false;
};

}
