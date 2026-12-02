#pragma once

#include <cerfcore/core/callback_list.h>
#include "../peripherals/usb/usb_device_port.h"

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>

namespace cerfcore {

class CerfEmulator;
class ChipIdeaUsbCore;
class EmulatedMemory;
class StateReader;
class StateWriter;

class ChipIdeaUsbDeviceOwner {
public:
    virtual std::mutex& DeviceLock() const       = 0;
    virtual void        DeviceInterruptsChanged() = 0;

protected:
    ~ChipIdeaUsbDeviceOwner() = default;
};

class ChipIdeaUsbDevice final : public UsbDevicePort {
public:
    ChipIdeaUsbDevice(CerfEmulator& emu, ChipIdeaUsbCore& core, uint32_t address_reserved,
                      ChipIdeaUsbDeviceOwner& owner);

    void Attach();
    void Reset();

    void WritePrime(uint32_t bits);
    void WriteFlush(uint32_t bits);
    void WriteDeviceAddress(uint32_t value);
    bool PullUpLocked() const;
    void Detach();
    void NotifyChange();

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

    bool         PullUp() const override;
    bool         HighSpeed() const override;
    void         BusReset() override;
    void         Suspend() override;
    UsbHandshake Setup(uint32_t ep, const uint8_t (&setup)[kSetupBytes]) override;
    UsbHandshake In(uint32_t ep, uint8_t* dst, uint32_t max, uint32_t& got) override;
    UsbHandshake Out(uint32_t ep, const uint8_t* src, uint32_t len) override;
    uint32_t     MaxPacket(uint32_t ep, bool in) const override;
    void         AddChangeListener(std::function<void()> fn) override;

private:
    static constexpr uint32_t kSlots = 32u;

    struct Slot {
        uint32_t dtd     = 0u;
        uint32_t moved   = 0u;
        bool     zlp_due = false;
    };

    static uint32_t SlotOf(uint32_t ep, bool in);

    bool         HighSpeedLocked() const;
    void         BusResetLocked();
    UsbHandshake SetupLocked(uint32_t ep, const uint8_t (&setup)[kSetupBytes]);
    UsbHandshake InLocked(uint32_t ep, uint8_t* dst, uint32_t max, uint32_t& got);
    UsbHandshake OutLocked(uint32_t ep, const uint8_t* src, uint32_t len);
    uint32_t     MaxPacketLocked(uint32_t ep, bool in) const;

    uint32_t QueueHead(uint32_t slot) const;
    bool     Enabled(uint32_t ep, bool in) const;
    bool     Stalled(uint32_t ep, bool in) const;
    bool     Primed(uint32_t slot) const;
    bool     Load(uint32_t slot, uint32_t dtd);
    void     Retire(uint32_t slot, uint32_t status);
    void     Unprime(uint32_t slot);
    uint32_t BufferAddress(uint32_t slot, uint32_t offset) const;
    void     Transfer(uint32_t slot, uint8_t* to_host, const uint8_t* from_host, uint32_t n);
    uint32_t Remaining(uint32_t slot) const;
    void     StoreRemaining(uint32_t slot, uint32_t remaining);

    CerfEmulator&            emu_;
    ChipIdeaUsbCore&         core_;
    const uint32_t           address_reserved_;
    ChipIdeaUsbDeviceOwner&  owner_;
    EmulatedMemory*          mem_ = nullptr;
    std::array<Slot, kSlots> slots_{};
    CallbackList<>           listeners_;
};

}
