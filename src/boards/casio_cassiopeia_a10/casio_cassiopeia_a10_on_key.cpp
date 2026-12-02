#include "casio_cassiopeia_a10_on_key.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/host/guest_deep_sleep.h>
#include "../../core/deferred_jobs.h"
#include "../../socs/hd6417096/hd6417096_on_key_input.h"
#include "casio_cassiopeia_a10_family_id.h"
#include "casio_cassiopeia_a10_nmi_line.h"

namespace cerfcore {

REGISTER_SERVICE(CasioCassiopeiaA10OnKey);

bool CasioCassiopeiaA10OnKey::ShouldRegister() {
    return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::CasioCassiopeiaA10;
}

void CasioCassiopeiaA10OnKey::OnReady() {
    on_key_input_ = &emu_.Get<Hd6417096OnKeyInput>();
    nmi_line_     = &emu_.Get<CasioCassiopeiaA10NmiLine>();
    GuestDeepSleep& sleep = emu_.Get<GuestDeepSleep>();
    sleep.RegisterUserWakeInput([this] {
        Hold(false);
        Release();
    });
    sleep.RegisterSleepEntryListener([this] { standby_.store(true, std::memory_order_release); });
    sleep.RegisterSleepListener([this](bool asleep) {
        if (!asleep) standby_.store(false, std::memory_order_release);
    });
}

void CasioCassiopeiaA10OnKey::SetHeld(bool down) {
    if (down && standby_.load(std::memory_order_acquire)) {
        emu_.Get<DeferredJobs>().Post([this] { emu_.Get<GuestDeepSleep>().Resume(); });
        return;
    }
    if (down) {
        Hold(true);
        return;
    }
    Release();
}

void CasioCassiopeiaA10OnKey::SetHeldFromHost(bool down) {
    emu_.Get<DeferredJobs>().PostToGuestThread([this, down] { SetHeld(down); });
}

void CasioCassiopeiaA10OnKey::Hold(bool cpu_running) {
    on_key_input_->SetOnKeyHeld(true, cpu_running);
    nmi_line_->SetOnKey(true);
}

void CasioCassiopeiaA10OnKey::Release() {
    on_key_input_->SetOnKeyHeld(false, false);
    nmi_line_->SetOnKey(false);
}

}
