#include <cerfcore/peripherals/peripheral_base.h>
#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include "msm8255_vpe_job.h"
#include "msm8255_vpe_regs.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include "../../peripherals/peripheral_dispatcher.h"
#include <cerfcore/state/state_stream.h>
#include "../irq_controller.h"
#include <cerfcore/socs/guest_cpu_reset.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>

namespace cerfcore {

namespace {

using namespace msm8255_vpe;

constexpr uint32_t kDl0Start = 1u;

constexpr uint32_t kMainRegs[] = {
    kRegSrcSize,   kRegSrcp0,       kRegSrcp1,      kRegSrcYstride,  kRegSrcFormat,   kRegSrcUnpack,
    kRegOpMode,    kRegPhaseXInit,  kRegPhaseYInit, kRegPhaseXStep,  kRegPhaseYStep,  kRegBlendWord,
    kRegOutFormat, kRegOutPack,     kRegOutSize,    kRegOutp0,       kRegOutp1,       kRegOutYstride,
    kRegBgp0,      kRegBgYstride,   kRegBgFormat,   kRegBgUnpack,    kRegSrcXy,       kRegBgXy,
    kRegSrcImageSize, kRegBgImageSize, kRegScaleConfig, kRegUnnamed10250};

constexpr uint32_t kDeintRegs[] = {0x30004u, 0x30010u, 0x30014u, 0x30018u, 0x3001Cu};

template <size_t N>
bool Listed(const uint32_t (&regs)[N], uint32_t off) {
    return std::find(std::begin(regs), std::end(regs), off) != std::end(regs);
}

class Msm8255Vpe : public Peripheral {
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

    uint32_t MmioBase() const override { return kVpeBase; }
    uint32_t MmioSize() const override { return kVpeSize; }

    uint32_t ReadWord(uint32_t addr) override {
        const uint32_t off = addr - kVpeBase;
        if (off == kRegIntrStatus) return intr_status_;
        if (off == kRegOpMode && op_mode_written_) return main_[(off - kMainBase) / 4u];
        HaltUnsupportedAccess("ReadWord", addr, 0);
    }

    void WriteWord(uint32_t addr, uint32_t value) override {
        const uint32_t off = addr - kVpeBase;
        if (off == kRegIntrEnable && (value & ~kIntrDl0RoiDone) == 0u) {
            intr_enable_ = value;
            PublishLine();
            return;
        }
        if (off == kRegIntrClear && (value & ~kIntrClearMask) == 0u) {
            intr_status_ &= ~value;
            PublishLine();
            return;
        }
        if (off == kRegDl0Start && value == kDl0Start) {
            emu_.Get<Msm8255VpeJob>().Run([this](uint32_t reg) { return Register(reg); });
            intr_status_ |= kIntrDl0RoiDone;
            PublishLine();
            return;
        }
        if (Listed(kMainRegs, off)) {
            main_[(off - kMainBase) / 4u] = value;
            if (off == kRegOpMode) op_mode_written_ = true;
            return;
        }
        if (Listed(kDeintRegs, off)) {
            deint_[(off - kDeintBase) / 4u] = value;
            return;
        }
        if (off >= kCoefBase && off < kCoefBase + 4u * kCoefWords && (value & ~kCoefMask) == 0u) {
            coef_[(off - kCoefBase) / 4u] = value;
            return;
        }
        HaltUnsupportedAccess("WriteWord", addr, value);
    }

    void SaveState(StateWriter& w) override {
        w.Write("vpe_main", main_);
        w.Write("vpe_deint", deint_);
        w.Write("vpe_coef", coef_);
        w.Write<uint32_t>("vpe_intr_enable", intr_enable_);
        w.Write<uint32_t>("vpe_intr_status", intr_status_);
        w.Write<uint8_t>("vpe_op_mode_written", op_mode_written_ ? 1u : 0u);
    }

    void RestoreState(StateReader& r) override {
        r.Read("vpe_main", main_);
        r.Read("vpe_deint", deint_);
        r.Read("vpe_coef", coef_);
        r.Read("vpe_intr_enable", intr_enable_);
        r.Read("vpe_intr_status", intr_status_);
        uint8_t written = 0u;
        r.Read("vpe_op_mode_written", written);
        op_mode_written_ = written != 0u;
    }

    void PostRestore() override { PublishLine(); }

private:
    uint32_t Register(uint32_t off) const {
        if (off >= kCoefBase && off < kCoefBase + 4u * kCoefWords) return coef_[(off - kCoefBase) / 4u];
        return main_[(off - kMainBase) / 4u];
    }

    void ResetState() {
        main_.fill(0u);
        deint_.fill(0u);
        coef_.fill(0u);
        intr_enable_     = 0u;
        intr_status_     = 0u;
        op_mode_written_ = false;
    }

    void PublishLine() {
        auto& vic = emu_.Get<IrqController>();
        if ((intr_status_ & intr_enable_) != 0u) {
            vic.AssertIrq(kVicLine);
        } else {
            vic.DeAssertIrq(kVicLine);
        }
    }

    std::array<uint32_t, kMainWords>  main_{};
    std::array<uint32_t, kDeintWords> deint_{};
    std::array<uint32_t, kCoefWords>  coef_{};
    uint32_t intr_enable_     = 0u;
    uint32_t intr_status_     = 0u;
    bool     op_mode_written_ = false;
};

}

REGISTER_SERVICE(Msm8255Vpe);

}
