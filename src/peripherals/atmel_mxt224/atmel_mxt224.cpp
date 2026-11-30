#include "../../core/board_parts.h"
#include "../atmel_maxtouch/maxtouch_controller.h"
#include "atmel_mxt224_map.h"
#include "atmel_mxt224_part_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>

#include <algorithm>
#include <array>

namespace cerfcore {

namespace {

constexpr const auto& kObjects = kMxt224Objects;

constexpr uint16_t kT28ModeOff = 2u;

constexpr MaxTouchLayout kLayout{0x80u, 0x01u, 0x16u, 0xABu, 16u, 14u, true, kObjects, kMxtT28, kT28ModeOff};

constexpr uint16_t kT20GripFirstOff = 1u;
constexpr uint16_t kT20GripLastOff  = 4u;
constexpr uint16_t kT20MaxTchsOff   = 5u;
constexpr uint16_t kT20SzThr1Off    = 7u;
constexpr uint16_t kT20SzThr2Off    = 8u;
constexpr uint16_t kT28CmdOff       = 1u;
constexpr uint8_t  kModeMax         = 4u;
constexpr uint8_t  kFreeRun         = 255u;
constexpr uint8_t  kRelUpdate       = 0x40u;

constexpr std::array<uint8_t, 6> kUnmodeledEnables = {kMxtT15, kMxtT19, kMxtT23, kMxtT24, kMxtT25, kMxtT27};

class AtmelMxt224 final : public MaxTouchController {
public:
    using MaxTouchController::MaxTouchController;

    bool ShouldRegister() override { return emu_.Get<BoardParts>().Has(PartId::AtmelMxt224); }

    const MaxTouchLayout& Layout() const override { return kLayout; }

protected:
    void RequirePartModeled(std::span<const uint8_t> config, uint16_t nvm_start) const override {
        auto&      fatal = emu_.Get<Fatal>();
        const auto at    = [&](uint8_t type, uint16_t offset) {
            return config[MxtFind(kObjects, type)->start + offset - nvm_start];
        };
        for (const uint8_t type : kUnmodeledEnables) {
            if ((at(type, 0u) & kMxtCtrlEnable) != 0u) fatal.Die("atmel mxt224: T%u is enabled (CTRL 0x%02X)", type, at(type, 0u));
        }
        const uint8_t t20 = at(kMxtT20, 0u);
        if ((t20 & kMxtCtrlEnable) != 0u) {
            for (uint16_t off = kT20GripFirstOff; off <= kT20GripLastOff; ++off) {
                if (at(kMxtT20, off) != 0u) fatal.Die("atmel mxt224: T20 grip boundary byte %u is %u", off, at(kMxtT20, off));
            }
            if ((t20 & kMxtCtrlRpten) != 0u || at(kMxtT20, kT20MaxTchsOff) != 0u ||
                at(kMxtT20, kT20SzThr1Off) <= kMxtContactArea || at(kMxtT20, kT20SzThr2Off) <= kMxtContactArea) {
                fatal.Die("atmel mxt224: T20 CTRL 0x%02X MAXTCHS %u SZTHR1 %u SZTHR2 %u", t20, at(kMxtT20, kT20MaxTchsOff),
                          at(kMxtT20, kT20SzThr1Off), at(kMxtT20, kT20SzThr2Off));
            }
        }
        const uint8_t t22 = at(kMxtT22, 0u);
        if ((t22 & kMxtCtrlEnable) != 0u && (t22 & kMxtCtrlRpten) != 0u) fatal.Die("atmel mxt224: T22 CTRL 0x%02X", t22);
        if (at(kMxtT28, 0u) != 0u || at(kMxtT28, kT28CmdOff) != 0u) {
            fatal.Die("atmel mxt224: T28 CTRL 0x%02X CMD 0x%02X", at(kMxtT28, 0u), at(kMxtT28, kT28CmdOff));
        }
        if (at(kMxtT28, kT28ModeOff) > kModeMax) fatal.Die("atmel mxt224: T28 MODE %u", at(kMxtT28, kT28ModeOff));
        for (const uint16_t off : {kMxtT7IdleAcqIntOff, kMxtT7ActvAcqIntOff}) {
            if (at(kMxtT7, off) == kFreeRun) fatal.Die("atmel mxt224: T7 byte %u selects free-run acquisition", off);
        }
        if ((at(kMxtT9, kMxtT9YEdgeCtrlOff) & kRelUpdate) != 0u) {
            fatal.Die("atmel mxt224: T9 YEDGECTRL 0x%02X", at(kMxtT9, kMxtT9YEdgeCtrlOff));
        }
        for (const uint16_t off : {kMxtT9XRangeOff, kMxtT9YRangeOff}) {
            const uint16_t range = cerf::le::U16(config.data() + MxtFind(kObjects, kMxtT9)->start + off - nvm_start);
            if (MxtRange12Bit(MxtEffectiveRange(range))) fatal.Die("atmel mxt224: T9 byte %u holds range %u", off, range);
        }
    }

    bool PartConfigError(std::span<const uint8_t>, uint16_t, uint8_t) const override { return false; }
};

}

REGISTER_SERVICE_AS(AtmelMxt224, MaxTouchController);

}
