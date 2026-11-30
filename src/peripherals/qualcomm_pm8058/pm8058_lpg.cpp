#include "pm8058_lpg.h"

#include "../../core/board_parts.h"
#include "qualcomm_pm8058_part_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr uint8_t kCtl0RampBits = 0x03u;

}

REGISTER_SERVICE(Pm8058Lpg);

bool Pm8058Lpg::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::QualcommPm8058);
}

void Pm8058Lpg::OnReady() {
    emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) { Reset(); });
}

void Pm8058Lpg::Reset() {
    for (auto& bank : ctl_) bank.fill(0u);
    bank_sel_ = 0u;
    bank_en_  = 0u;
}

void Pm8058Lpg::WriteReg(uint16_t reg, uint8_t value) {
    if (reg == kRegBankSel) {
        if (value >= kBanks) emu_.Get<Fatal>().Die("pm8058 lpg: bank select 0x%02X", value);
        bank_sel_ = value;
        return;
    }
    if (reg == kRegBankEn) {
        bank_en_ = value;
        return;
    }
    if (reg == kRegCtlBase && (value & kCtl0RampBits) != 0u) {
        emu_.Get<Fatal>().Die("pm8058 lpg: bank %u ctl0 0x%02X starts the lookup-table ramp", bank_sel_, value);
    }
    ctl_[bank_sel_][reg - kRegCtlBase] = value;
}

void Pm8058Lpg::SaveState(StateWriter& w) {
    for (uint32_t b = 0; b < kBanks; ++b) w.WriteBytes("pm8058_lpg_ctl", ctl_[b].data(), ctl_[b].size());
    w.Write<uint8_t>("pm8058_lpg_bank_sel", bank_sel_);
    w.Write<uint8_t>("pm8058_lpg_bank_en", bank_en_);
}

void Pm8058Lpg::RestoreState(StateReader& r) {
    for (uint32_t b = 0; b < kBanks; ++b) r.ReadBytes("pm8058_lpg_ctl", ctl_[b].data(), ctl_[b].size());
    r.Read("pm8058_lpg_bank_sel", bank_sel_);
    r.Read("pm8058_lpg_bank_en", bank_en_);
}

}
