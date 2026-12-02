#include "casio_pocketpostpet_side_buttons.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/state/state_stream.h>
#include "../../socs/vr41xx/vr41xx_giu.h"
#include "casio_pocketpostpet_family_id.h"

namespace cerfcore {

REGISTER_SERVICE(CasioPocketpostpetSideButtons);

bool CasioPocketpostpetSideButtons::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetBoardFamilyId() == BoardFamilyId::CasioPocketpostpet;
}

void CasioPocketpostpetSideButtons::OnReady() { giu_ = &emu_.Get<Vr41xxGiu>(); }

void CasioPocketpostpetSideButtons::SetButton(uint16_t mask, bool pressed) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (pressed) {
        pending_ |= static_cast<uint16_t>(mask & ~status_);
        status_ |= mask;
    } else {
        status_ &= static_cast<uint16_t>(~mask);
    }
    PublishLocked(false);
}

uint16_t CasioPocketpostpetSideButtons::Status() {
    std::lock_guard<std::mutex> lk(mtx_);
    return status_;
}

uint16_t CasioPocketpostpetSideButtons::Mask() {
    std::lock_guard<std::mutex> lk(mtx_);
    return mask_;
}

uint16_t CasioPocketpostpetSideButtons::Pending() {
    std::lock_guard<std::mutex> lk(mtx_);
    return pending_;
}

void CasioPocketpostpetSideButtons::WriteMask(uint16_t value) {
    std::lock_guard<std::mutex> lk(mtx_);
    mask_ = value;
    PublishLocked(false);
}

void CasioPocketpostpetSideButtons::ClearPending(uint16_t value) {
    std::lock_guard<std::mutex> lk(mtx_);
    pending_ &= static_cast<uint16_t>(~value);
    PublishLocked(false);
}

void CasioPocketpostpetSideButtons::PowerOn() {
    std::lock_guard<std::mutex> lk(mtx_);
    mask_    = 0;
    pending_ = 0;
    PublishLocked(false);
}

void CasioPocketpostpetSideButtons::SaveState(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mtx_);
    w.Write("side_mask", mask_);
    w.Write("side_pending", pending_);
}

void CasioPocketpostpetSideButtons::RestoreState(StateReader& r) {
    std::lock_guard<std::mutex> lk(mtx_);
    r.Read("side_mask", mask_);
    r.Read("side_pending", pending_);
    status_ = 0;
}

void CasioPocketpostpetSideButtons::PostRestore() {
    std::lock_guard<std::mutex> lk(mtx_);
    PublishLocked(true);
}

void CasioPocketpostpetSideButtons::PublishLocked(bool force) {
    const bool asserted = (pending_ & mask_ & kInterruptLines) != 0;
    if (asserted == asserted_ && !force) return;
    asserted_ = asserted;
    giu_->SetPinLevel(kGiuPin, !asserted);
}

}
