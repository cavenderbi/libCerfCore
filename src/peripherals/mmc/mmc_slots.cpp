#include "mmc_slots.h"

#include <cerfcore/core/cerf_emulator.h>

namespace cerfcore {

REGISTER_SERVICE(MmcSlots);

void MmcSlots::Attach(uint32_t slot, MmcCard& card) {
    cards_[slot] = &card;
}

MmcCard* MmcSlots::Card(uint32_t slot) const {
    const auto it = cards_.find(slot);
    return it == cards_.end() ? nullptr : it->second;
}

void MmcSlots::SetInterruptListener(uint32_t slot, std::function<void()> listener) {
    interrupt_listeners_[slot] = std::move(listener);
}

void MmcSlots::SignalInterruptChange(uint32_t slot) const {
    interrupt_listeners_.at(slot)();
}

}
