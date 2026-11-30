#include "ti_drv8601.h"

#include "../../core/board_parts.h"
#include "ti_drv8601_part_id.h"
#include "ti_drv8601_wiring.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/host/machine_object_tree.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/hibernation.h>

namespace cerfcore {

REGISTER_SERVICE(TiDrv8601);

bool TiDrv8601::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::TiDrv8601);
}

void TiDrv8601::OnReady() {
    emu_.Get<MachineObjectTree>().Add(&motor_);
    emu_.Get<GuestCpuReset>().RegisterResetReleaseListener([this] { InputsChanged(); });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] { InputsChanged(); });
}

void TiDrv8601::InputsChanged() {
    const auto& wiring  = emu_.Get<TiDrv8601Wiring>();
    const bool  enabled = wiring.EnableHigh();
    if (enabled && !wiring.InputDriven()) {
        emu_.Get<Fatal>().Die("ti drv8601: EN is high while IN floats");
    }
    driving_.store(enabled, std::memory_order_release);
    motor_.Refresh();
}

}
