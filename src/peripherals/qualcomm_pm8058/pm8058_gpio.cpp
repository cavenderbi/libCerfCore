#include "pm8058_gpio.h"

#include "../../core/board_parts.h"
#include "qualcomm_pm8058_part_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

/* Linux drivers/mfd/pm8058-core.c pm8058_gpio_mux_cfg:
   "bit 7 - write / bit 6:4 - bank select", the low nibble carrying that
   bank's contents. */
constexpr uint8_t kWrite      = 1u << 7;
constexpr uint8_t kBankShift  = 4u;
constexpr uint8_t kBankMask   = 0x7u;
constexpr uint8_t kDataMask   = 0xFu;

constexpr uint32_t kBankDirection = 1u;
constexpr uint8_t  kDirShift      = 2u;
constexpr uint8_t  kDirMask       = 0x3u;
constexpr uint8_t  kDirOutput     = 0x2u;

}  // namespace

bool Pm8058Gpio::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::QualcommPm8058);
}

void Pm8058Gpio::OnReady() {
    Reset();
    emu_.Get<GuestCpuReset>().RegisterResetListener(
        [this](ResetLineKind) { Reset(); });
}

void Pm8058Gpio::Reset() {
    for (uint32_t g = 0; g < kGpios; ++g) {
        read_bank_[g] = 0;
        for (uint32_t b = 0; b < kBanks; ++b) bank_data_[g][b] = 0;
    }
}

uint8_t Pm8058Gpio::ReadReg(uint16_t reg) {
    const uint32_t gpio = (uint32_t)(reg - kRegBase);
    return (uint8_t)(bank_data_[gpio][read_bank_[gpio]] & kDataMask);
}

void Pm8058Gpio::WriteReg(uint16_t reg, uint8_t value) {
    const uint32_t gpio = (uint32_t)(reg - kRegBase);
    const uint32_t bank = (value >> kBankShift) & kBankMask;

    if (bank >= kBanks) {
        emu_.Get<Fatal>().Die(
            "pm8058 gpio %u: the 0x%02X written to register 0x%03X selects "
            "bank %u, and only banks 0 through %u are named",
            gpio, value, reg, bank, kBanks - 1u);
    }

    if ((value & kWrite) != 0u) {
        bank_data_[gpio][bank] = (uint8_t)(value & kDataMask);
        config_listeners_.Call();
    } else {
        read_bank_[gpio] = (uint8_t)bank;
    }
}

bool Pm8058Gpio::DrivesOutput(uint32_t gpio) const {
    return ((bank_data_[gpio][kBankDirection] >> kDirShift) & kDirMask) == kDirOutput;
}

void Pm8058Gpio::SaveState(StateWriter& w) {
    for (uint32_t g = 0; g < kGpios; ++g) {
        w.Write<uint8_t>("read_bank", read_bank_[g]);
        for (uint32_t b = 0; b < kBanks; ++b) w.Write<uint8_t>("bank_data", bank_data_[g][b]);
    }
}

void Pm8058Gpio::RestoreState(StateReader& r) {
    for (uint32_t g = 0; g < kGpios; ++g) {
        r.Read("read_bank", read_bank_[g]);
        if (read_bank_[g] >= kBanks) {
            r.Reject(
                "pm8058 gpio %u: restored read bank %u is outside the %u the "
                "part has", g, read_bank_[g], kBanks);
        }
        for (uint32_t b = 0; b < kBanks; ++b) r.Read("bank_data", bank_data_[g][b]);
    }
}

REGISTER_SERVICE(Pm8058Gpio);

}
