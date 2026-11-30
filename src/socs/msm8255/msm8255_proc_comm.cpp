#include "msm8255_proc_comm.h"

#include "msm8255_id.h"
#include "msm8255_system_power.h"
#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>

namespace cerfcore {

namespace {

constexpr uint32_t kPcomResetChip    = 3u;
constexpr uint32_t kPcomPowerDown    = 10u;
constexpr uint32_t kPcomResetChipImm = 42u;

}

REGISTER_SERVICE(Msm8255ProcComm);

bool Msm8255ProcComm::ShouldRegister() {
    return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
}

void Msm8255ProcComm::Run(uint32_t command) {
    switch (command) {
    case kPcomPowerDown:
        emu_.Get<Msm8255SystemPower>().PowerDown();
        return;
    case kPcomResetChip:
    case kPcomResetChipImm:
        emu_.Get<Msm8255SystemPower>().ResetChip();
        return;
    default:
        emu_.Get<Fatal>().Die("msm8255 proc_comm: command %u is not modeled", command);
    }
}

}
