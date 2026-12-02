#include "pcmcia_swap_gap.h"

#include "pcmcia_card.h"
#include "pcmcia_card_catalog.h"
#include "pcmcia_card_identity.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/state/state_stream.h>

#include <utility>

namespace cerfcore {

PcmciaSwapGap::PcmciaSwapGap(CerfEmulator& emu, Seat seat)
    : emu_(emu), seat_(std::move(seat)), gap_(emu, [this] { SeatHeld(); }) {}

PcmciaSwapGap::~PcmciaSwapGap() = default;

void PcmciaSwapGap::Open() {
    std::lock_guard<std::mutex> lk(mtx_);
    held_.reset();
    gap_.Open();
}

bool PcmciaSwapGap::Hold(std::unique_ptr<PcmciaCard>& card, bool& replaced) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!gap_.IsOpen()) return false;
    replaced = held_ != nullptr;
    held_    = std::move(card);
    return true;
}

bool PcmciaSwapGap::Drop() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!gap_.IsOpen() || !held_) return false;
    held_.reset();
    return true;
}

std::optional<InsertedItem> PcmciaSwapGap::HeldItem() const {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!held_) return std::nullopt;
    return InsertedItem{held_->SaveId(), held_->DisplayName(), held_->Facts()};
}

void PcmciaSwapGap::SeatHeld() {
    std::unique_ptr<PcmciaCard> card;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        card = std::move(held_);
    }
    if (card) seat_(std::move(card));
}

void PcmciaSwapGap::Save(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mtx_);
    gap_.Save(w);
    w.Write<uint8_t>("held", held_ ? 1u : 0u);
    if (held_) PcmciaCardIdentity{held_->SaveId(), held_->SaveBinding()}.Save(w, "held_");
}

void PcmciaSwapGap::Restore(StateReader& r) {
    gap_.Restore(r);
    uint8_t held = 0;
    r.Read("held", held);
    std::unique_ptr<PcmciaCard> card;
    if (held != 0u) {
        const PcmciaCardIdentity identity = PcmciaCardIdentity::Restore(r, "held_");
        card = emu_.Get<PcmciaCardCatalog>().TryCreate(identity.id, identity.binding);
        if (!card) r.Reject("PC Card '%s' is unknown to this build", identity.id.c_str());
    }
    std::lock_guard<std::mutex> lk(mtx_);
    held_ = std::move(card);
}

void PcmciaSwapGap::PostRestore() { gap_.PostRestore(); }

}
