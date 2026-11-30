#include "nokia_sea_ray_panel_dcs.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>
#include "../../socs/msm8255/msm8255_gpio_bus.h"
#include "nokia_sea_ray_family_id.h"
#include "nokia_sea_ray_panel_te.h"

#include <bit>
#include <iterator>

namespace cerfcore {

namespace {

constexpr uint32_t kDcsGetPowerMode        = 0x0Au;
constexpr uint32_t kDcsEnterSleepMode      = 0x10u;
constexpr uint32_t kDcsExitSleepMode       = 0x11u;
constexpr uint32_t kDcsEnterPartialMode    = 0x12u;
constexpr uint32_t kDcsEnterNormalMode     = 0x13u;
constexpr uint32_t kDcsSetDisplayOff       = 0x28u;
constexpr uint32_t kDcsSetDisplayOn        = 0x29u;
constexpr uint32_t kDcsSetPartialRows      = 0x30u;
constexpr uint32_t kDcsSetTearOff          = 0x34u;
constexpr uint32_t kDcsSetTearOn           = 0x35u;
constexpr uint32_t kDcsSetAddressMode      = 0x36u;
constexpr uint32_t kDcsSetPixelFormat      = 0x3Au;
constexpr uint32_t kDcsSetTearScanline     = 0x44u;
constexpr uint32_t kDcsWriteBrightness     = 0x51u;
constexpr uint32_t kDcsWriteControlDisplay = 0x53u;
constexpr uint32_t kDcsWritePowerSave      = 0x55u;
constexpr uint32_t kDcsReadId1             = 0xDAu;
constexpr uint32_t kDcsReadId3             = 0xDCu;

constexpr uint32_t kId1Data = 0xFEu;
constexpr uint32_t kId3Data = 0x96u;

constexpr uint32_t kDsiDcsShortReadResponse1Byte = 0x21u;
constexpr uint32_t kDsiHeaderDataShift           = 8u;
constexpr uint32_t kDsiHeaderEccShift            = 24u;
constexpr uint32_t kDsiHeaderEccParity[] = {0xF12CB7u, 0xF2555Bu, 0x749A6Du,
                                            0xB8E38Eu, 0xDF03F0u, 0xEFFC00u};

constexpr uint32_t DsiHeaderEcc(uint32_t header) {
    uint32_t ecc = 0u;
    for (uint32_t bit = 0u; bit < std::size(kDsiHeaderEccParity); ++bit) {
        if ((std::popcount(header & kDsiHeaderEccParity[bit]) & 1) != 0) ecc |= 1u << bit;
    }
    return ecc;
}

constexpr uint32_t DcsShortReadResponse(uint32_t data) {
    const uint32_t header = kDsiDcsShortReadResponse1Byte | (data << kDsiHeaderDataShift);
    return header | (DsiHeaderEcc(header) << kDsiHeaderEccShift);
}

static_assert(DcsShortReadResponse(kId1Data) == 0x0100FE21u);
static_assert(DcsShortReadResponse(kId3Data) == 0x27009621u);

constexpr uint32_t kTearModeVblank     = 0u;
constexpr uint32_t kDisplayOnFillByte  = 0u;
constexpr uint32_t kAddressModeDefault = 0u;
constexpr uint32_t kPixelFormat16Bpp   = 0x05u;

constexpr uint32_t kPanelResetPin = 79u;

constexpr uint32_t kPartialRowsParameters = 4u;
constexpr uint32_t kFirstLineNumber       = 1u;
constexpr uint32_t kResetFirstLine        = 0u;

constexpr uint32_t kStateDisplayOn = 1u << 0;
constexpr uint32_t kStateSleeping  = 1u << 1;
constexpr uint32_t kStatePartial   = 1u << 2;
constexpr uint32_t kStateFlags     = kStateDisplayOn | kStateSleeping | kStatePartial;
constexpr uint32_t kFirstLineShift = 8u;
constexpr uint32_t kLastLineShift  = 20u;
constexpr uint32_t kLineMask       = 0xFFFu;
static_assert(kNokiaSeaRayPanelHeight <= kLineMask);

constexpr uint32_t kPowerModeDisplayOn = 1u << 2;
constexpr uint32_t kPowerModeNormal    = 1u << 3;
constexpr uint32_t kPowerModeSleepOut  = 1u << 4;
constexpr uint32_t kPowerModePartial   = 1u << 5;

}

bool NokiaSeaRayPanelDcs::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
}

void NokiaSeaRayPanelDcs::OnReady() {
    te_ = &emu_.Get<NokiaSeaRayPanelTe>();
    PowerOnReset();
    emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) { PowerOnReset(); });
    emu_.Get<Msm8255GpioBus>().AddOutputListener(kPanelResetPin, [this](Msm8255GpioOutput level) {
        SetResetLine(level == Msm8255GpioOutput::kLow);
    });
}

void NokiaSeaRayPanelDcs::SetResetLine(bool asserted) {
    if (asserted == reset_held_) return;
    reset_held_ = asserted;
    LOG(Lcd, "nokia lumia 800 panel: reset line %s by gpio %u\n", asserted ? "asserted" : "released",
        kPanelResetPin);
    if (asserted) ResetPanelState();
}

void NokiaSeaRayPanelDcs::RequireReleased(uint32_t command) const {
    if (!reset_held_) return;
    emu_.Get<Fatal>().Die(
        "nokia lumia 800 mddi panel: display command 0x%02X while gpio %u holds the panel in reset",
        command, kPanelResetPin);
}

void NokiaSeaRayPanelDcs::PowerOnReset() {
    ResetPanelState();
    size_latch_.Reset();
}

void NokiaSeaRayPanelDcs::ResetPanelState() {
    brightness_      = 0u;
    control_display_ = 0u;
    power_save_      = 0u;
    Store(kStateSleeping, kResetFirstLine, kNokiaSeaRayPanelHeight);
    te_->PowerOn();
}

void NokiaSeaRayPanelDcs::RequireParameters(uint32_t command, uint32_t have, uint32_t want) {
    if (have == want) return;
    emu_.Get<Fatal>().Die(
        "nokia lumia 800 mddi panel: the display driver issued command 0x%02X with %u "
        "parameters, and this panel models it with %u", command, have, want);
}

void NokiaSeaRayPanelDcs::Execute(uint32_t command, const uint8_t* parameters, uint32_t count) {
    RequireReleased(command);
    switch (command) {
        case kDcsEnterSleepMode:
            RequireParameters(command, count, 0u);
            Set(kStateSleeping, true);
            te_->SetScanning(false);
            return;
        case kDcsExitSleepMode:
            RequireParameters(command, count, 0u);
            Set(kStateSleeping, false);
            te_->SetScanning(true);
            return;
        case kDcsSetDisplayOff:
            RequireParameters(command, count, 0u);
            Set(kStateDisplayOn, false);
            return;
        case kDcsSetTearOff:
            RequireParameters(command, count, 0u);
            te_->SetTearOff();
            return;
        case kDcsSetDisplayOn:
            if (count != 0u) {
                RequireParameters(command, count, 1u);
                if (parameters[0] != kDisplayOnFillByte) {
                    emu_.Get<Fatal>().Die(
                        "nokia lumia 800 mddi panel: set_display_on with parameter 0x%02X",
                        parameters[0]);
                }
            }
            Set(kStateDisplayOn, true);
            size_latch_.PublishOnce(emu_, !Has(kStateSleeping));
            return;
        case kDcsEnterPartialMode:
            RequireParameters(command, count, 0u);
            Set(kStatePartial, true);
            return;
        case kDcsEnterNormalMode:
            RequireParameters(command, count, 0u);
            Set(kStatePartial, false);
            return;
        case kDcsSetPartialRows:
            RequireParameters(command, count, kPartialRowsParameters);
            SetPartialRows((uint32_t{parameters[0]} << 8) | parameters[1],
                           (uint32_t{parameters[2]} << 8) | parameters[3]);
            return;
        case kDcsWriteBrightness:
            RequireParameters(command, count, 1u);
            brightness_ = parameters[0];
            return;
        case kDcsWriteControlDisplay:
            RequireParameters(command, count, 1u);
            control_display_ = parameters[0];
            return;
        case kDcsWritePowerSave:
            RequireParameters(command, count, 1u);
            power_save_ = parameters[0];
            return;
        case kDcsSetTearOn:
            RequireParameters(command, count, 1u);
            if (parameters[0] != kTearModeVblank) {
                emu_.Get<Fatal>().Die("nokia lumia 800 mddi panel: set_tear_on mode %u",
                                      parameters[0]);
            }
            te_->SetTearLine(0u);
            return;
        case kDcsSetAddressMode:
            RequireParameters(command, count, 1u);
            if (parameters[0] != kAddressModeDefault) {
                emu_.Get<Fatal>().Die(
                    "nokia lumia 800 mddi panel: set_address_mode 0x%02X is not modeled",
                    parameters[0]);
            }
            return;
        case kDcsSetTearScanline:
            RequireParameters(command, count, 2u);
            te_->SetTearLine((uint32_t{parameters[0]} << 8) | parameters[1]);
            return;
        case kDcsSetPixelFormat:
            RequireParameters(command, count, 1u);
            if (parameters[0] != kPixelFormat16Bpp) {
                emu_.Get<Fatal>().Die(
                    "nokia lumia 800 mddi panel: the display driver set pixel format 0x%02X, and "
                    "this panel presents 16 bits per pixel", parameters[0]);
            }
            return;
        default:
            break;
    }
    emu_.Get<Fatal>().Die(
        "nokia lumia 800 mddi panel: the display driver issued display command 0x%02X with %u "
        "parameters, and this panel models no such command", command, count);
}

void NokiaSeaRayPanelDcs::SetPartialRows(uint32_t first_line, uint32_t last_line) {
    if (first_line < kFirstLineNumber || last_line < kFirstLineNumber ||
        first_line > kNokiaSeaRayPanelHeight || last_line > kNokiaSeaRayPanelHeight) {
        emu_.Get<Fatal>().Die(
            "nokia lumia 800 mddi panel: set_partial_rows %u..%u outside lines %u..%u",
            first_line, last_line, kFirstLineNumber, kNokiaSeaRayPanelHeight);
    }
    Store(state_.load(std::memory_order_relaxed) & kStateFlags, first_line, last_line);
}

bool NokiaSeaRayPanelDcs::Has(uint32_t flag) const {
    return (state_.load(std::memory_order_relaxed) & flag) != 0u;
}

void NokiaSeaRayPanelDcs::Set(uint32_t flag, bool on) {
    const uint32_t s = state_.load(std::memory_order_relaxed);
    state_.store(on ? s | flag : s & ~flag, std::memory_order_release);
}

void NokiaSeaRayPanelDcs::Store(uint32_t flags, uint32_t first_line, uint32_t last_line) {
    state_.store(flags | first_line << kFirstLineShift | last_line << kLastLineShift,
                 std::memory_order_release);
}

uint32_t NokiaSeaRayPanelDcs::ReadResponse(uint32_t command) const {
    RequireReleased(command);
    switch (command) {
        case kDcsReadId1:      return DcsShortReadResponse(kId1Data);
        case kDcsReadId3:      return DcsShortReadResponse(kId3Data);
        case kDcsGetPowerMode: return DcsShortReadResponse(PowerMode());
        default:               break;
    }
    emu_.Get<Fatal>().Die(
        "nokia lumia 800 mddi panel: the display driver read display command 0x%02X, and this "
        "panel answers only its identification and power mode reads", command);
}

uint32_t NokiaSeaRayPanelDcs::PowerMode() const {
    uint32_t mode = 0u;
    if (Has(kStateDisplayOn)) mode |= kPowerModeDisplayOn;
    if (!Has(kStateSleeping)) mode |= kPowerModeSleepOut;
    mode |= Has(kStatePartial) ? kPowerModePartial : kPowerModeNormal;
    return mode;
}

NokiaSeaRayPanelWindow NokiaSeaRayPanelDcs::Window() const {
    const uint32_t s = state_.load(std::memory_order_acquire);
    return {(s & kStateDisplayOn) != 0u && (s & kStateSleeping) == 0u,
            (s & kStatePartial) != 0u,
            (s >> kFirstLineShift) & kLineMask,
            (s >> kLastLineShift) & kLineMask};
}

void NokiaSeaRayPanelDcs::SaveState(StateWriter& w) {
    const uint32_t s = state_.load(std::memory_order_relaxed);
    size_latch_.SaveState(w);
    w.Write<uint32_t>("brightness", brightness_);
    w.Write<uint32_t>("control_display", control_display_);
    w.Write<uint32_t>("power_save", power_save_);
    w.Write<uint32_t>("display_on", (s & kStateDisplayOn) != 0u ? 1u : 0u);
    w.Write<uint32_t>("sleeping", (s & kStateSleeping) != 0u ? 1u : 0u);
    w.Write<uint32_t>("partial_mode", (s & kStatePartial) != 0u ? 1u : 0u);
    w.Write<uint32_t>("partial_first_line", (s >> kFirstLineShift) & kLineMask);
    w.Write<uint32_t>("partial_last_line", (s >> kLastLineShift) & kLineMask);
    w.Write<uint32_t>("reset_held", reset_held_ ? 1u : 0u);
    te_->SaveState(w);
}

void NokiaSeaRayPanelDcs::RestoreState(StateReader& r) {
    uint32_t on    = 0u;
    uint32_t sleep = 0u;
    uint32_t part  = 0u;
    uint32_t first = 0u;
    uint32_t last  = 0u;
    uint32_t held  = 0u;
    size_latch_.RestoreState(r);
    r.Read("brightness", brightness_);
    r.Read("control_display", control_display_);
    r.Read("power_save", power_save_);
    r.Read("display_on", on);
    r.Read("sleeping", sleep);
    r.Read("partial_mode", part);
    r.Read("partial_first_line", first);
    r.Read("partial_last_line", last);
    r.Read("reset_held", held);
    te_->RestoreState(r);
    reset_held_ = held != 0u;
    Store((on != 0u ? kStateDisplayOn : 0u) | (sleep != 0u ? kStateSleeping : 0u) |
              (part != 0u ? kStatePartial : 0u),
          first, last);
}

REGISTER_SERVICE(NokiaSeaRayPanelDcs);

}
