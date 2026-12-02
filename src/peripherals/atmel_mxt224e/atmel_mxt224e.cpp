#include "../../core/board_parts.h"
#include "../atmel_maxtouch/maxtouch_config_checks.h"
#include "../atmel_maxtouch/maxtouch_controller.h"
#include "atmel_mxt224e_map.h"
#include "atmel_mxt224e_part_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>

#include <algorithm>
#include <array>

namespace cerfcore {

namespace {

constexpr MaxTouchLayout kLayout{kMxt224eFamilyId, kMxt224eVariantId, kMxt224eVersion, kMxt224eBuild,
                                 kMxt224eMatrixX,  kMxt224eMatrixY,   false,           kMxt224eObjects,
                                 kMxtT46,          kMxt224eT46ModeOff, kMxt224eFreeRun};

constexpr uint8_t  kModeMax      = 6u;
constexpr uint16_t kRangeMin     = 127u;
constexpr uint16_t kRangeMax     = 4095u;
constexpr uint8_t  kMinSize10Bit = 3u;
constexpr uint8_t  kMinSize12Bit = 7u;

constexpr std::array<uint8_t, 8> kUnmodeledEnables = {kMxtT15, kMxtT19, kMxtT23, kMxtT25,
                                                      kMxtT40, kMxtT42, kMxtT47, kMxtT48};

class AtmelMxt224e final : public MaxTouchController {
public:
    using MaxTouchController::MaxTouchController;

    bool ShouldRegister() override { return emu_.Get<BoardParts>().Has(PartId::AtmelMxt224e); }

    const MaxTouchLayout& Layout() const override { return kLayout; }

protected:
    void RequirePartModeled(std::span<const uint8_t> config, uint16_t nvm_start) const override {
        auto&      fatal = emu_.Get<Fatal>();
        const auto at    = [&](uint16_t addr) { return config[addr - nvm_start]; };
        for (const MaxTouchObject& o : kMxt224eObjects) {
            if (std::find(kUnmodeledEnables.begin(), kUnmodeledEnables.end(), o.type) == kUnmodeledEnables.end()) {
                continue;
            }
            if ((at(o.start) & kMxtCtrlEnable) != 0u) {
                fatal.Die("atmel mxt224e: T%u is enabled (CTRL 0x%02X)", o.type, at(o.start));
            }
        }
        if (at(kMxt224eT25Start + 1u) != 0u) fatal.Die("atmel mxt224e: T25 command 0x%02X", at(kMxt224eT25Start + 1u));
        if (at(kMxt224eT46Start) != 0u) fatal.Die("atmel mxt224e: T46 CTRL 0x%02X", at(kMxt224eT46Start));
        const uint8_t mode = at(kMxt224eT46Start + kMxt224eT46ModeOff);
        if (mode > kModeMax) fatal.Die("atmel mxt224e: T46 MODE %u", mode);
    }

    bool PartConfigError(std::span<const uint8_t> config, uint16_t nvm_start, uint8_t mode) const override {
        const auto     at        = [&](uint16_t addr) { return config[addr - nvm_start]; };
        const uint16_t x_range   = cerf::le::U16(config.data() + kMxt224eT9Start + kMxtT9XRangeOff - nvm_start);
        const uint16_t y_range   = cerf::le::U16(config.data() + kMxt224eT9Start + kMxtT9YRangeOff - nvm_start);
        const auto     bad_range = [](uint16_t r) { return r > kRangeMax || (r != 0u && r < kRangeMin); };
        if (bad_range(x_range) || bad_range(y_range)) return true;
        const uint8_t x_min = MxtRange12Bit(MxtEffectiveRange(x_range)) ? kMinSize12Bit : kMinSize10Bit;
        const uint8_t y_min = MxtRange12Bit(MxtEffectiveRange(y_range)) ? kMinSize12Bit : kMinSize10Bit;
        if (at(kMxt224eT9Start + kMxtT9XSizeOff) < x_min || at(kMxt224eT9Start + kMxtT9YSizeOff) < y_min) return true;
        return !emu_.Get<MaxTouchConfigChecks>().GeometryFits(*this, config, nvm_start, mode);
    }
};

}

REGISTER_SERVICE_AS(AtmelMxt224e, MaxTouchController);

}
