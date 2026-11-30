#include "maxtouch_config_checks.h"

#include "maxtouch_controller.h"
#include "maxtouch_wiring.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>

namespace cerfcore {

namespace {

constexpr uint8_t kT9DisAmp   = 0x04u;
constexpr uint8_t kT9DisVect  = 0x08u;
constexpr uint8_t kT18DisMntr = 0x80u;

constexpr uint8_t kT7IntervalMin = 4u;

}

bool MaxTouchConfigChecks::ShouldRegister() { return emu_.TryGet<MaxTouchWiring>() != nullptr; }

void MaxTouchConfigChecks::RequireCoreModeled(const MaxTouchController& chip) const {
    auto&          fatal = emu_.Get<Fatal>();
    const uint16_t t7    = chip.Start(kMxtT7);
    const uint16_t t9    = chip.Start(kMxtT9);
    const uint16_t t18   = chip.Start(kMxtT18);
    if ((chip.Config(t18 + kMxtT18CtrlOff) & ~(kMxtT18Mode | kT18DisMntr)) != 0u) {
        fatal.Die("maxtouch: T18 CTRL 0x%02X", chip.Config(t18 + kMxtT18CtrlOff));
    }
    if (chip.Config(t18 + kMxtT18CommandOff) > kMxtT18ChgLow) {
        fatal.Die("maxtouch: T18 COMMAND %u", chip.Config(t18 + kMxtT18CommandOff));
    }
    const uint8_t ctrl    = chip.Config(t9 + kMxtT9CtrlOff);
    const bool    enabled = (ctrl & kMxtCtrlEnable) != 0u;
    if (enabled && (ctrl & kMxtCtrlRpten) != 0u && (ctrl & (kT9DisAmp | kT9DisVect)) != (kT9DisAmp | kT9DisVect)) {
        fatal.Die("maxtouch: T9 reports amplitude or vector changes (CTRL 0x%02X)", ctrl);
    }
    const uint8_t touches = chip.Config(t9 + kMxtT9NumTouchOff);
    if (enabled && (touches == 0u || touches > kMxtT9Touches)) fatal.Die("maxtouch: T9 NUMTOUCH %u", touches);
    for (const uint16_t offset : {kMxtT7IdleAcqIntOff, kMxtT7ActvAcqIntOff}) {
        const uint8_t interval = chip.Config(t7 + offset);
        if (interval != 0u && interval < kT7IntervalMin) {
            fatal.Die("maxtouch: T7 byte %u holds acquisition interval %u", offset, interval);
        }
    }
}

bool MaxTouchConfigChecks::GeometryFits(const MaxTouchController& chip, std::span<const uint8_t> config,
                                        uint16_t nvm_start, uint8_t mode) const {
    const uint16_t t9      = chip.Start(kMxtT9);
    const uint32_t x_lines = kMxtNativeXLines + mode;
    const uint32_t y_lines = kMxtNativeLines - x_lines;
    const uint32_t x_end   = static_cast<uint32_t>(config[t9 + kMxtT9XOriginOff - nvm_start]) +
                           config[t9 + kMxtT9XSizeOff - nvm_start];
    const uint32_t y_end = static_cast<uint32_t>(config[t9 + kMxtT9YOriginOff - nvm_start]) +
                           config[t9 + kMxtT9YSizeOff - nvm_start];
    return x_end <= x_lines && y_end <= y_lines;
}

REGISTER_SERVICE(MaxTouchConfigChecks);

}
