#include "pm8058_gpio.h"

#include "pm8058_irq.h"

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

constexpr uint32_t kBankPower   = 0u;
constexpr uint8_t  kModeEnabled = 0x1u;

constexpr uint32_t kBankDirection = 1u;
constexpr uint8_t  kDirShift      = 2u;
constexpr uint8_t  kDirMask       = 0x3u;
constexpr uint8_t  kDirInput      = 0x0u;
constexpr uint8_t  kDirBoth       = 0x1u;
constexpr uint8_t  kDirOutput     = 0x2u;
constexpr uint8_t  kDirOff        = 0x3u;
constexpr uint8_t  kOpenDrain     = 0x2u;
constexpr uint8_t  kOutputHigh    = 0x1u;

constexpr uint32_t kBankPull     = 2u;
constexpr uint8_t  kPullShift    = 1u;
constexpr uint8_t  kPullMask     = 0x7u;
constexpr uint8_t  kPullUpLast   = 0x3u;
constexpr uint8_t  kPullDown     = 0x4u;
constexpr uint8_t  kPullNone     = 0x5u;

constexpr uint32_t kBankBuffer = 3u;
constexpr uint8_t  kDisable    = 0x1u;

constexpr uint32_t kBankFunction  = 4u;
constexpr uint8_t  kFunctionShift = 1u;
constexpr uint8_t  kFunctionMask  = 0x7u;
constexpr uint8_t  kFunctionGpio  = 0x0u;

constexpr uint32_t kBankPolarity   = 5u;
constexpr uint8_t  kNotInverted    = 0x8u;

constexpr uint8_t BankBit(uint32_t bank) { return (uint8_t)(1u << bank); }

constexpr uint8_t kDriveBanks =
    BankBit(kBankPower) | BankBit(kBankDirection) | BankBit(kBankBuffer) | BankBit(kBankFunction);
constexpr uint8_t kInputBanks = kDriveBanks | BankBit(kBankPull);

}  // namespace

bool Pm8058Gpio::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::QualcommPm8058);
}

void Pm8058Gpio::OnReady() {
    Reset();
    emu_.Get<GuestCpuReset>().RegisterResetListener(
        [this](ResetLineKind) { Reset(); });
    auto& irq = emu_.Get<Pm8058Irq>();
    for (uint32_t g = 0; g < kGpios; ++g) irq.PublishSourceLevel(kFirstIrq + g, std::nullopt);
}

void Pm8058Gpio::Reset() {
    for (uint32_t g = 0; g < kGpios; ++g) {
        read_bank_[g] = 0;
        written_[g]   = 0;
        for (uint32_t b = 0; b < kBanks; ++b) bank_data_[g][b] = 0;
        bank_data_[g][kBankPolarity] = kNotInverted;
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
        written_[gpio] |= BankBit(bank);
        config_listeners_.Call();
    } else {
        read_bank_[gpio] = (uint8_t)bank;
    }
}

uint8_t Pm8058Gpio::Mode(uint32_t gpio) const {
    return (bank_data_[gpio][kBankDirection] >> kDirShift) & kDirMask;
}

bool Pm8058Gpio::Written(uint32_t gpio, uint8_t banks) const {
    return (written_[gpio] & banks) == banks;
}

bool Pm8058Gpio::Tristated(uint32_t gpio) const {
    return (bank_data_[gpio][kBankBuffer] & kDisable) != 0u;
}

bool Pm8058Gpio::ModeEnabled(uint32_t gpio) const {
    return (bank_data_[gpio][kBankPower] & kModeEnabled) != 0u;
}

bool Pm8058Gpio::GpioFunction(uint32_t gpio) const {
    return ((bank_data_[gpio][kBankFunction] >> kFunctionShift) & kFunctionMask) == kFunctionGpio;
}

bool Pm8058Gpio::Active(uint32_t gpio) const {
    return !Tristated(gpio) && ModeEnabled(gpio);
}

bool Pm8058Gpio::DrivesOutput(uint32_t gpio) const {
    const uint8_t mode = Mode(gpio);
    return Active(gpio) && (mode == kDirOutput || mode == kDirBoth);
}

Pm8058Gpio::PinDrive Pm8058Gpio::Drive(uint32_t gpio) const {
    if (!Written(gpio, kDriveBanks)) return PinDrive::kUnknown;
    if (Tristated(gpio)) return PinDrive::kNone;
    if (!ModeEnabled(gpio) || !GpioFunction(gpio)) return PinDrive::kUnknown;
    const uint8_t mode = Mode(gpio);
    if (mode == kDirOff || mode == kDirInput) return PinDrive::kUnknown;
    const uint8_t out = bank_data_[gpio][kBankDirection];
    if ((out & kOutputHigh) == 0u) return PinDrive::kLow;
    return (out & kOpenDrain) != 0u ? PinDrive::kUnknown : PinDrive::kHigh;
}

Pm8058Gpio::PinInput Pm8058Gpio::Input(uint32_t gpio) const {
    if (!Written(gpio, kInputBanks) || !Active(gpio) || !GpioFunction(gpio) ||
        Mode(gpio) != kDirInput) {
        return PinInput::kUnknown;
    }
    const uint8_t pull = (bank_data_[gpio][kBankPull] >> kPullShift) & kPullMask;
    if (pull <= kPullUpLast) return PinInput::kPullUp;
    if (pull == kPullDown) return PinInput::kPullDown;
    if (pull == kPullNone) return PinInput::kFloating;
    return PinInput::kUnknown;
}

bool Pm8058Gpio::Inverted(uint32_t gpio) const {
    return (bank_data_[gpio][kBankPolarity] & kNotInverted) == 0u;
}

void Pm8058Gpio::SaveState(StateWriter& w) {
    for (uint32_t g = 0; g < kGpios; ++g) {
        w.Write<uint8_t>("read_bank", read_bank_[g]);
        w.Write<uint8_t>("written_banks", written_[g]);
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
        r.Read("written_banks", written_[g]);
        for (uint32_t b = 0; b < kBanks; ++b) r.Read("bank_data", bank_data_[g][b]);
    }
}

REGISTER_SERVICE(Pm8058Gpio);

}
