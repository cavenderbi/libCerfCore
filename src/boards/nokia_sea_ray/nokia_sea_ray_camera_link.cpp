#include "../../peripherals/smia_camera_sensor/smia_camera_sensor.h"
#include "../../socs/msm8255/msm8255_clock_rates.h"
#include "../../socs/msm8255/msm8255_vfe.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "nokia_sea_ray_family_id.h"

namespace cerfcore {

namespace {

class NokiaSeaRayCameraLink : public Service, public Msm8255CamifInput {
public:
    using Service::Service;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    void OnReady() override {
        sensor_ = &emu_.Get<SmiaCameraSensor>();
        vfe_    = &emu_.Get<Msm8255Vfe>();
        sensor_->SetExternalClock([this] {
            return emu_.Get<Msm8255ClockRates>().GrantedClockHz(kMsm8255CameraClock);
        });
        sensor_->AddFrameListener([this](SmiaFrameEdge edge) {
            switch (edge) {
            case SmiaFrameEdge::kStart: vfe_->FrameStart(); break;
            case SmiaFrameEdge::kEnd:   vfe_->FrameEnd(); break;
            case SmiaFrameEdge::kAbort: vfe_->FrameAbort(); break;
            }
        });
        vfe_->AttachCamifInput(*this);
        emu_.Get<GuestCycleClock>().RegisterRateListener([this] { vfe_->RetimeEpochs(); });
    }

    bool LineTick(uint32_t line, uint64_t& tick) override { return sensor_->LineTick(line, tick); }

    uint64_t CycleOfTick(uint64_t tick) override { return sensor_->CycleOfTick(tick); }

private:
    SmiaCameraSensor* sensor_ = nullptr;
    Msm8255Vfe*       vfe_    = nullptr;
};

}

REGISTER_SERVICE(NokiaSeaRayCameraLink);

}
