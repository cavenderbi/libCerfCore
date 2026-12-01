#include "mmc_card.h"

#include "mmc_slots.h"

#include <cerfcore/core/cerf_emulator.h>

namespace cerfcore {

void MmcCard::OnReady() {
    emu_.Get<MmcSlots>().Attach(SlotIndex(), *this);
}

}
