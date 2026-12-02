#include <cerfcore/core/service.h>

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "../../socs/vr41xx/vr41xx_giu.h"
#include "casio_pocketpostpet_family_id.h"

namespace cerfcore {

namespace {

class CasioPocketpostpetDcdInput : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetBoardFamilyId() == BoardFamilyId::CasioPocketpostpet;
    }

    void OnReady() override { emu_.Get<Vr41xxGiu>().SetPinLevel(Vr41xxGiu::kDcdPin, true); }
};

}

REGISTER_SERVICE(CasioPocketpostpetDcdInput);

}
