#include <cerfcore/peripherals/peripheral_base.h>
#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include "msm8255_pixel_format.h"
#include "msm8255_reg_fields.h"
#include "msm8255_rotator_regs.h"
#include "../../lcd/plane_fetch.h"
#include "../../lcd/plane_pack.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/cpu/emulated_memory.h>
#include "../../peripherals/peripheral_dispatcher.h"
#include <cerfcore/state/state_stream.h>
#include "../irq_controller.h"
#include <cerfcore/socs/guest_cpu_reset.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <vector>

namespace cerfcore {

namespace {

using namespace msm8255_rotator;
using namespace msm8255_pixel_format;
using namespace msm8255_reg_fields;

constexpr uint32_t kStartJob   = 1u;
constexpr uint32_t kResetUnit  = 1u;
constexpr uint32_t kIdleStatus = 0u;

constexpr uint32_t kSrcFormatModeled = 0xFFu | kFormatAlphaEnable | (3u << kFormatCppShift) |
                                       (3u << kFormatUnpackShift) | kFormatTight | kFormatAlignMsb |
                                       (3u << kFormatPlanesShift) | kSrcFetchTileSize | (3u << kFormatFrameShift);

constexpr uint32_t kJobRegs[] = {kRegSrcSize,    kRegSrcp0,     kRegSrcp1,      kRegSrcp2,
                                 kRegSrcYstride1, kRegSrcYstride2, kRegSrcFormat, kRegSrcUnpack,
                                 kRegSubBlockCfg, kRegOutPack,   kRegOutp0,      kRegOutp1,
                                 kRegOutYstride1, kRegSrcXy,     kRegSrcImageSize};

constexpr uint32_t kZeroOnlyRegs[] = {kRegUnnamed1118, kRegUnnamed1174, kRegOutYstride2};

constexpr uint32_t kComponentBitsMask = 0x3Fu;
constexpr uint32_t kChromaH2v1        = 1u;
constexpr uint32_t kChromaH1v2        = 2u;
constexpr uint32_t kChromaElements    = 2u;
constexpr uint32_t kComponentCb       = 1u;
constexpr uint32_t kComponentCr       = 2u;

template <size_t N>
bool Listed(const uint32_t (&regs)[N], uint32_t off) {
    return std::find(std::begin(regs), std::end(regs), off) != std::end(regs);
}

uint32_t TurnChroma(uint32_t chroma) {
    if (chroma == kChromaH2v1) return kChromaH1v2;
    if (chroma == kChromaH1v2) return kChromaH2v1;
    return chroma;
}

class Msm8255Rotator : public Peripheral {
public:
    using Peripheral::Peripheral;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
    }

    void OnReady() override {
        emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) {
            ResetState();
            PublishLine();
        });
        emu_.Get<PeripheralDispatcher>().Register(this);
    }

    uint32_t MmioBase() const override { return kRotatorBase; }
    uint32_t MmioSize() const override { return kRotatorSize; }

    uint32_t ReadWord(uint32_t addr) override {
        const uint32_t off = addr - kRotatorBase;
        if (off == kRegIntrStatus) return intr_status_;
        if (off == kRegActive) return kIdleStatus;
        HaltUnsupportedAccess("ReadWord", addr, 0);
    }

    void WriteWord(uint32_t addr, uint32_t value) override {
        const uint32_t off = addr - kRotatorBase;
        if (off == kRegIntrEnable && (value & ~kIntrMask) == 0u) {
            intr_enable_ = value;
            PublishLine();
            return;
        }
        if (off == kRegIntrClear && (value & ~kIntrMask) == 0u) {
            intr_status_ &= ~value;
            PublishLine();
            return;
        }
        if (off == kRegStart && value == kStartJob) {
            RunJob();
            intr_status_ |= kIntrDone;
            PublishLine();
            return;
        }
        if (off == kRegSwReset && value == kResetUnit) {
            ResetState();
            PublishLine();
            return;
        }
        if (off == kRegMaxBurst) {
            max_burst_ = value;
            return;
        }
        if (Listed(kJobRegs, off) || (Listed(kZeroOnlyRegs, off) && value == 0u)) {
            job_[(off - kJobBase) / 4u] = value;
            return;
        }
        HaltUnsupportedAccess("WriteWord", addr, value);
    }

    void SaveState(StateWriter& w) override {
        w.Write("rotator_job_registers", job_);
        w.Write<uint32_t>("rotator_intr_enable", intr_enable_);
        w.Write<uint32_t>("rotator_intr_status", intr_status_);
        w.Write<uint32_t>("rotator_max_burst", max_burst_);
    }

    void RestoreState(StateReader& r) override {
        r.Read("rotator_job_registers", job_);
        r.Read("rotator_intr_enable", intr_enable_);
        r.Read("rotator_intr_status", intr_status_);
        r.Read("rotator_max_burst", max_burst_);
    }

    void PostRestore() override { PublishLine(); }

private:
    uint32_t Reg(uint32_t off) const { return job_[(off - kJobBase) / 4u]; }

    PlaneLayout OutputLayout(uint32_t format, uint32_t chroma, bool rot90) {
        if (chroma == 0u) {
            return emu_.Get<Msm8255PixelFormat>().Decode(format & ~(3u << kFormatFrameShift), Reg(kRegOutPack),
                                                         "rotator output", 0u);
        }
        const uint32_t pack = Reg(kRegOutPack);
        const uint32_t c0 = pack & 0xFFu, c1 = (pack >> 8) & 0xFFu;
        if ((pack >> 16) != 0u || (c0 != kComponentCb && c0 != kComponentCr) ||
            (c1 != kComponentCb && c1 != kComponentCr) || c0 == c1) {
            emu_.Get<Fatal>().Die("msm8255 rotator: output pack pattern %08X for chroma sampling %u is not modeled",
                                  pack, chroma);
        }
        const uint32_t word = (format & (kComponentBitsMask | kFormatTight | kFormatAlignMsb)) |
                              ((kChromaElements - 1u) << kFormatUnpackShift) |
                              (kPlanesPseudoPlanar << kFormatPlanesShift) |
                              ((rot90 ? TurnChroma(chroma) : chroma) << kFormatChromaShift);
        return emu_.Get<Msm8255PixelFormat>().Decode(word, pack, "rotator output", 0u);
    }

    void RunJob() {
        auto& fatal = emu_.Get<Fatal>();
        const uint32_t cfg  = Reg(kRegSubBlockCfg);
        const uint32_t size = Reg(kRegSrcSize);
        const uint32_t raw  = Reg(kRegSrcFormat);
        const uint32_t w = Low(size, kSizeMask), h = High(size, kSizeMask);
        if ((cfg & ~kSubModeled) != 0u || (cfg & kSubRotOn) == 0u || (raw & ~kSrcFormatModeled) != 0u || w == 0u ||
            h == 0u) {
            fatal.Die("msm8255 rotator: sub-block config %08X with source format %08X size %08X is not modeled", cfg,
                      raw, size);
        }
        const uint32_t chroma = (cfg >> kSubChromaShift) & 3u;
        const uint32_t format = raw & ~kSrcFetchTileSize;

        PlaneSource src;
        src.layout  = emu_.Get<Msm8255PixelFormat>().Decode(format | (chroma << kFormatChromaShift),
                                                            Reg(kRegSrcUnpack), "rotator source", 0u);
        src.base    = {Reg(kRegSrcp0), Reg(kRegSrcp1), Reg(kRegSrcp2)};
        src.stride  = {Low(Reg(kRegSrcYstride1)), High(Reg(kRegSrcYstride1)), Low(Reg(kRegSrcYstride2))};
        src.x       = Low(Reg(kRegSrcXy), kSizeMask);
        src.y       = High(Reg(kRegSrcXy), kSizeMask);
        src.w       = w;
        src.h       = h;
        src.frame_w = Low(Reg(kRegSrcImageSize), kSizeMask);
        src.frame_h = High(Reg(kRegSrcImageSize), kSizeMask);
        auto& mem = emu_.Get<EmulatedMemory>();
        emu_.Get<PlaneFetch>().Fetch(
            src, [&mem](uint32_t address, uint8_t* dst, uint32_t bytes) { mem.CopyOut(address, dst, bytes); },
            scratch_, source_);

        const bool rot90 = (cfg & kSubRot90) != 0u;
        const uint32_t out_w = rot90 ? h : w, out_h = rot90 ? w : h;
        emu_.Get<PlaneFetch>().RotateFlip(source_, out_w, out_h, rot90, (cfg & kSubFlipLr) != 0u,
                                          (cfg & kSubFlipUd) != 0u, frame_);

        PlaneSource dst;
        dst.layout = OutputLayout(format, chroma, rot90);
        dst.base   = {Reg(kRegOutp0), Reg(kRegOutp1), 0u};
        dst.stride = {Low(Reg(kRegOutYstride1)), High(Reg(kRegOutYstride1)), 0u};
        dst.w      = out_w;
        dst.h      = out_h;
        emu_.Get<PlanePack>().Pack(dst, false, frame_, [&mem](uint32_t address, const uint8_t* bytes, uint32_t n) {
            mem.CopyIn(address, bytes, n);
        });
    }

    void ResetState() {
        job_.fill(0u);
        intr_enable_ = 0u;
        intr_status_ = 0u;
        max_burst_   = 0u;
    }

    void PublishLine() {
        auto& vic = emu_.Get<IrqController>();
        if ((intr_status_ & intr_enable_) != 0u) {
            vic.AssertIrq(kVicLine);
        } else {
            vic.DeAssertIrq(kVicLine);
        }
    }

    std::array<uint32_t, kJobWords> job_{};
    uint32_t                 intr_enable_ = 0u;
    uint32_t                 intr_status_ = 0u;
    uint32_t                 max_burst_   = 0u;
    PlaneFetch::Scratch      scratch_;
    std::vector<PlaneSample> source_;
    std::vector<PlaneSample> frame_;
};

}

REGISTER_SERVICE(Msm8255Rotator);

}
