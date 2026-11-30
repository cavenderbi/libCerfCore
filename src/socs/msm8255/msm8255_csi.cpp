#include <cerfcore/peripherals/peripheral_base.h>
#include <cerfcore/boards/board_context.h>
#include "msm8255_clock_rates.h"
#include "msm8255_clock_reset.h"
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include "../../peripherals/peripheral_dispatcher.h"
#include <cerfcore/state/state_stream.h>
#include <cerfcore/socs/guest_cpu_reset.h>

#include <array>
#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kCsiBase = 0xA6100000u;
constexpr uint32_t kCsiSize = 0x400u;

constexpr uint32_t kCsiResetClocks[] = {kMsm8255CsiClock, 320u, 321u};

constexpr uint32_t kRegPhyControl         = 0x00u;
constexpr uint32_t kRegProtocolControl    = 0x04u;
constexpr uint32_t kRegInterruptStatus    = 0x08u;
constexpr uint32_t kRegInterruptMask      = 0x0Cu;
constexpr uint32_t kRegCalibrationControl = 0x18u;
constexpr uint32_t kRegPhyD1Control       = 0x20u;
constexpr uint32_t kRegCameraCntl         = 0x24u;
constexpr uint32_t kRegPhyD2Control       = 0x2Cu;
constexpr uint32_t kRegPhyD3Control       = 0x30u;
constexpr uint32_t kRegPhyD0Control       = 0x34u;
constexpr uint32_t kRegPhyD0Control2      = 0x38u;
constexpr uint32_t kRegPhyClControl       = 0x48u;
constexpr uint32_t kWordCount             = kRegPhyClControl / 4u + 1u;

constexpr bool Readable(uint32_t off) {
    return off == kRegPhyControl || off == kRegProtocolControl || off == kRegCalibrationControl ||
           off == kRegCameraCntl || (off >= kRegPhyD0Control2 && off <= kRegPhyClControl);
}

constexpr bool Stored(uint32_t off) {
    return Readable(off) || off == kRegInterruptMask || off == kRegPhyD1Control || off == kRegPhyD2Control ||
           off == kRegPhyD3Control || off == kRegPhyD0Control;
}

class Msm8255Csi : public Peripheral {
public:
    using Peripheral::Peripheral;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
    }

    void OnReady() override {
        clock_reset_ = &emu_.Get<Msm8255ClockReset>();
        for (uint32_t clock : kCsiResetClocks) clock_reset_->RegisterListener(clock, [this] { ResetState(); });
        emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) { ResetState(); });
        emu_.Get<PeripheralDispatcher>().Register(this);
    }

    uint32_t MmioBase() const override { return kCsiBase; }
    uint32_t MmioSize() const override { return kCsiSize; }

    uint32_t ReadWord(uint32_t addr) override {
        RequireReleased(addr);
        const uint32_t off = addr - kCsiBase;
        if ((off % 4u) == 0u && Readable(off)) return regs_[off / 4u];
        HaltUnsupportedAccess("ReadWord", addr, 0);
    }

    void WriteWord(uint32_t addr, uint32_t value) override {
        RequireReleased(addr);
        const uint32_t off = addr - kCsiBase;
        if (off == kRegInterruptStatus) return;
        if ((off % 4u) == 0u && Stored(off)) {
            regs_[off / 4u] = value;
            return;
        }
        HaltUnsupportedAccess("WriteWord", addr, value);
    }

    void SaveState(StateWriter& w) override {
        w.Write("csi_regs", regs_);
    }

    void RestoreState(StateReader& r) override { r.Read("csi_regs", regs_); }

private:
    void RequireReleased(uint32_t addr) const {
        for (uint32_t clock : kCsiResetClocks) clock_reset_->RequireReleased(clock, addr);
    }

    void ResetState() { regs_.fill(0u); }

    Msm8255ClockReset*               clock_reset_ = nullptr;
    std::array<uint32_t, kWordCount> regs_{};
};

}

REGISTER_SERVICE(Msm8255Csi);

}
