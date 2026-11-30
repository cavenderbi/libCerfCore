#include "msm8255_vfe_bus.h"

#include "msm8255_id.h"
#include "msm8255_vfe_regs.h"
#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/cpu/emulated_memory.h>

namespace cerfcore {

namespace {

using namespace msm8255_vfe;

constexpr uint32_t kReloadableMasters = kImageMasters + kStatsMasters;
constexpr uint32_t kPingPongMask      = (1u << kReloadableMasters) - 1u;

constexpr uint32_t kImageLinesMask     = 0xFFFu;
constexpr uint32_t kImageUnitsShift    = 16u;
constexpr uint32_t kImageUnitsMask     = 0x1FFu;
constexpr uint32_t kImageUnitBytes     = 16u;
constexpr uint32_t kStrideShift        = 16u;
constexpr uint32_t kStrideMask         = 0xFFFu;
constexpr uint32_t kStrideUnitBytes    = 8u;
constexpr uint8_t  kBlankFill          = 0x80u;
constexpr uint8_t  kBlankStatsFill     = 0x00u;

constexpr uint32_t kFramedropPeriodMask = 0x1Fu;
constexpr uint32_t kFramedropPairs[kMsm8255VfeFramedropUnits][2] = {
    {kRegFramedropEncYCfg, kRegFramedropEncYPattern},
    {kRegFramedropEncCbcrCfg, kRegFramedropEncCbcrPattern},
    {kRegFramedropViewYCfg, kRegFramedropViewYPattern},
    {kRegFramedropViewCbcrCfg, kRegFramedropViewCbcrPattern}};

constexpr uint32_t kXbarMastersPerWord = 4u;
constexpr uint32_t kXbarFieldShift     = 8u;
constexpr uint32_t kXbarViewPipe       = 1u << 0;
constexpr uint32_t kXbarChromaPlane    = 1u << 1;
constexpr uint32_t kViewUnitBase       = 2u;

uint32_t Word(std::span<const uint32_t> config, uint32_t off) { return config[off / 4u]; }

}

REGISTER_SERVICE(Msm8255VfeBus);

bool Msm8255VfeBus::ShouldRegister() {
    return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
}

void Msm8255VfeBus::Reload(uint32_t masters) { ping_pong_ &= ~(masters & kPingPongMask); }

uint32_t Msm8255VfeBus::CompleteFrame(std::span<const uint32_t> config) {
    std::array<bool, kMsm8255VfeFramedropUnits> kept{};
    for (uint32_t unit = 0; unit < kMsm8255VfeFramedropUnits; ++unit) kept[unit] = AdvanceFramedrop(config, unit);
    uint32_t written = 0u;
    for (uint32_t m = 0; m < kImageMasters; ++m) {
        const uint32_t base = kRegImageMaster0 + m * kImageMasterStride;
        if ((Word(config, base + kMasterCfg) & kMasterCfgEnable) == 0u) continue;
        if (!kept[FramedropUnit(config, m)]) continue;
        const uint32_t bit = 1u << m;
        WriteBlankPlane(Word(config, base + ((ping_pong_ & bit) != 0u ? kMasterPong : kMasterPing)) & kBufferAddressMask,
                        Word(config, base + kMasterImageSize), Word(config, base + kMasterBufferCfg));
        ping_pong_ ^= bit;
        written |= bit;
    }
    const uint32_t comp = Word(config, kRegIrqCompMask);
    uint32_t irq     = 0u;
    uint32_t grouped = 0u;
    for (uint32_t g = 0; g < kImageComposites; ++g) {
        const uint32_t group = (comp >> (8u * g)) & kCompositeMasterMask;
        grouped |= group;
        if (group != 0u && (written & group) == group) irq |= 1u << (kIrq0CompositeFirstBit + g);
    }
    if ((written & ~grouped) != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vfe: image masters 0x%02X complete outside composite mask 0x%08X",
                              written, comp);
    }
    const uint32_t module_cfg = Word(config, kRegModuleCfg);
    for (uint32_t s = 0; s < kStatsMasters; ++s) {
        if (((module_cfg >> kStatsEnableBits[s]) & 1u) == 0u) continue;
        const uint32_t base = kRegStatsMaster0 + s * kStatsMasterStride;
        const uint32_t bit  = 1u << (kStatsPingPongFirstBit + s);
        WriteBlankStats(s, Word(config, base + ((ping_pong_ & bit) != 0u ? kStatsPong : kStatsPing)) & kBufferAddressMask);
        ping_pong_ ^= bit;
        irq |= 1u << (kIrq0StatsFirstBit + s) | kIrq0StatsComposite;
    }
    return irq;
}

void Msm8255VfeBus::ResetFramedrop() { framedrop_position_.fill(0u); }

void Msm8255VfeBus::WriteBlankStats(uint32_t module, uint32_t address) {
    if (module >= kStatsWithOutput) {
        emu_.Get<Fatal>().Die("msm8255 vfe: stats module %u output is not modeled", module);
    }
    line_.assign(kStatsOutputBytes[module], kBlankStatsFill);
    emu_.Get<EmulatedMemory>().CopyIn(address, line_.data(), kStatsOutputBytes[module]);
}

uint32_t Msm8255VfeBus::FramedropUnit(std::span<const uint32_t> config, uint32_t master) const {
    const uint32_t word  = Word(config, master < kXbarMastersPerWord ? kRegBusXbarCfg0 : kRegBusXbarCfg1);
    const uint32_t field = word >> (kXbarFieldShift * (master % kXbarMastersPerWord));
    return ((field & kXbarViewPipe) != 0u ? kViewUnitBase : 0u) + ((field & kXbarChromaPlane) != 0u ? 1u : 0u);
}

bool Msm8255VfeBus::AdvanceFramedrop(std::span<const uint32_t> config, uint32_t unit) {
    const uint32_t cfg = Word(config, kFramedropPairs[unit][0]);
    if ((cfg & ~kFramedropPeriodMask) != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vfe: frame drop config 0x%08X at 0x%03X is not modeled", cfg,
                              kFramedropPairs[unit][0]);
    }
    const uint32_t period   = cfg + 1u;
    const uint32_t position = framedrop_position_[unit] % period;
    framedrop_position_[unit] = (position + 1u) % period;
    return ((Word(config, kFramedropPairs[unit][1]) >> position) & 1u) != 0u;
}

void Msm8255VfeBus::WriteBlankPlane(uint32_t address, uint32_t image_size, uint32_t buffer_cfg) {
    const uint32_t lines  = (image_size & kImageLinesMask) + 1u;
    const uint32_t bytes  = (((image_size >> kImageUnitsShift) & kImageUnitsMask) + 1u) * kImageUnitBytes;
    const uint32_t stride = ((buffer_cfg >> kStrideShift) & kStrideMask) * kStrideUnitBytes;
    if (stride < bytes) {
        emu_.Get<Fatal>().Die("msm8255 vfe: write master stride %u under line length %u is not modeled", stride,
                              bytes);
    }
    line_.assign(bytes, kBlankFill);
    auto& mem = emu_.Get<EmulatedMemory>();
    for (uint32_t l = 0; l < lines; ++l) mem.CopyIn(address + l * stride, line_.data(), bytes);
}

void Msm8255VfeBus::SaveState(StateWriter& w) const {
    w.Write<uint32_t>("vfe_bus_ping_pong", ping_pong_);
    w.Write("vfe_bus_framedrop_position", framedrop_position_);
}

void Msm8255VfeBus::RestoreState(StateReader& r) {
    r.Read("vfe_bus_ping_pong", ping_pong_);
    r.Read("vfe_bus_framedrop_position", framedrop_position_);
}

}
