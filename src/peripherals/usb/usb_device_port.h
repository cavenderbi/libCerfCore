#pragma once

#include "usb_device.h"

#include <cstdint>
#include <functional>

namespace cerfcore {

enum class UsbHandshake : uint8_t { kAck, kNak, kStall, kNoResponse, kBabble };

class UsbDevicePort {
public:
    static constexpr uint32_t kSetupBytes = UsbDevice::SetupPacket::kSize;

    virtual bool         PullUp() const                                             = 0;
    virtual bool         HighSpeed() const                                          = 0;
    virtual void         BusReset()                                                 = 0;
    virtual void         Suspend()                                                  = 0;
    virtual UsbHandshake Setup(uint32_t ep, const uint8_t (&setup)[kSetupBytes])    = 0;
    virtual UsbHandshake In(uint32_t ep, uint8_t* dst, uint32_t max, uint32_t& got) = 0;
    virtual UsbHandshake Out(uint32_t ep, const uint8_t* src, uint32_t len)         = 0;
    virtual uint32_t     MaxPacket(uint32_t ep, bool in) const                      = 0;
    virtual void         AddChangeListener(std::function<void()> fn)                = 0;

protected:
    ~UsbDevicePort() = default;
};

}
