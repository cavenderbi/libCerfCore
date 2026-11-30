#include "casio_jx670_rate_ladder.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include "casio_jx670_family_id.h"

namespace cerfcore {

bool CasioJx670RateLadder::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetBoardFamilyId() == BoardFamilyId::CasioJx670;
}

/* loc_F62984 @0xF6298C-@0xF629C0: li $v1 select + li $a1 doubler pairs skipped by
   btnez on slti 0x2711 / 0x3A99 / 0x4A39 / 0x6591 and slt 0x9C41, at @0xF62990 /
   @0xF6299A / @0xF629A4 / @0xF629AE / @0xF629B8. */
bool CasioJx670RateLadder::Lookup(uint32_t select, bool doubler, uint32_t& hz) const {
    switch (select) {
        case 0x40u: hz = 8000u;  break;
        case 0x10u: hz = 11025u; break;
        case 0x30u: hz = 16000u; break;
        case 0x00u: hz = 22050u; break;
        default: return false;
    }
    if (doubler) hz *= 2u;
    return true;
}

uint32_t CasioJx670RateLadder::RequireRate(uint32_t select, bool doubler) const {
    uint32_t hz = 0;
    if (Lookup(select, doubler, hz)) return hz;
    emu_.Get<Fatal>().Die("EM-500 audio 0x0880 rate select 0x%02X is not a loc_F62984 ladder "
                          "select", select);
}

REGISTER_SERVICE(CasioJx670RateLadder);

}
