#pragma once

#include <cerfcore/core/service.h>
#include "../../peripherals/usb/usb_connector.h"

#include <functional>

namespace cerfcore {

class NokiaSeaRayUsbConnector : public Service {
public:
    explicit NokiaSeaRayUsbConnector(CerfEmulator& emu);

    bool ShouldRegister() override;
    void OnReady() override;
    void OnShutdown() override;

    UsbCable Cable() const { return connector_.Cable(); }
    void     PlugCharger();
    void     AddChangeListener(std::function<void()> fn) { connector_.AddChangeListener(std::move(fn)); }

private:
    UsbConnector connector_;
};

}
