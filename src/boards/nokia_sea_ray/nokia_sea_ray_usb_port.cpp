#include "../../socs/msm8255/msm8255_usb_port.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"
#include "nokia_sea_ray_usb_connector.h"

#include <utility>

namespace cerfcore {

namespace {

class NokiaSeaRayUsbPort : public Msm8255UsbPort {
public:
    using Msm8255UsbPort::Msm8255UsbPort;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    void OnReady() override { connector_ = &emu_.Get<NokiaSeaRayUsbConnector>(); }

    Msm8255UsbAttachment Attachment() const override {
        switch (connector_->Cable()) {
        case UsbCable::kHostPort: return Msm8255UsbAttachment::kStandardHostPort;
        case UsbCable::kCharger:  return Msm8255UsbAttachment::kDedicatedCharger;
        case UsbCable::kNone:     break;
        }
        return Msm8255UsbAttachment::kNone;
    }

    void AddChangeListener(std::function<void()> fn) override { connector_->AddChangeListener(std::move(fn)); }

private:
    NokiaSeaRayUsbConnector* connector_ = nullptr;
};

}

REGISTER_SERVICE_AS(NokiaSeaRayUsbPort, Msm8255UsbPort);

}
