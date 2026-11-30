#include "msm8255_npa_clients.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>

namespace cerfcore {

namespace {

constexpr char kBusArbiterResource[] = "/bus/arbiter";

class Msm8255NpaBusArbiter : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetSocId() == SocId::Msm8255;
    }

    void OnReady() override {
        emu_.Get<Msm8255NpaClients>().RegisterPerClientResource(kBusArbiterResource);
    }
};

}

REGISTER_SERVICE(Msm8255NpaBusArbiter);

}
