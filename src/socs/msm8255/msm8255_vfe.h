#pragma once

#include <cerfcore/peripherals/peripheral_base.h>

#include "../../execution/guest_cycle_clock.h"
#include "msm8255_vfe_regs.h"

#include <array>
#include <cstdint>

namespace cerfcore {

class Msm8255VfeBus;

class Msm8255CamifInput {
public:
    virtual bool     LineTick(uint32_t line, uint64_t& tick) = 0;
    virtual uint64_t CycleOfTick(uint64_t tick)               = 0;

protected:
    ~Msm8255CamifInput() = default;
};

class Msm8255Vfe : public Peripheral {
public:
    using Peripheral::Peripheral;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t MmioBase() const override { return msm8255_vfe::kVfeBase; }
    uint32_t MmioSize() const override { return msm8255_vfe::kVfeSize; }

    uint32_t ReadWord(uint32_t addr) override;
    void     WriteWord(uint32_t addr, uint32_t value) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;
    void PostRestore() override;

    void FrameStart();
    void FrameEnd();
    void FrameAbort();
    void AttachCamifInput(Msm8255CamifInput& input) { camif_input_ = &input; }
    void RetimeEpochs();

private:
    void WriteCamifCommand(uint32_t addr, uint32_t value);
    void WriteGlobalReset(uint32_t addr, uint32_t value);
    void WriteAxiCmd(uint32_t addr, uint32_t value);
    void WriteTestGenCmd(uint32_t addr, uint32_t value);
    void ArmEpochs();
    void DisarmEpochs();
    void EpochReached(uint32_t epoch);
    void ResetModules();
    void ResetState();
    void PublishLine();

    Msm8255VfeBus*     bus_         = nullptr;
    Msm8255CamifInput* camif_input_ = nullptr;
    GuestCycleClock*   clock_       = nullptr;

    std::array<GuestCycleClock::Event*, msm8255_vfe::kEpochCount> epoch_event_{};
    std::array<uint64_t, msm8255_vfe::kEpochCount>                epoch_tick_{};
    std::array<uint8_t, msm8255_vfe::kEpochCount>                 epoch_pending_{};
    bool axi_halted_        = false;
    bool framedrop_written_ = false;

    std::array<uint32_t, msm8255_vfe::kConfigWordCount> config_{};
    std::array<uint32_t, msm8255_vfe::kConfigWordCount> pending_{};
    std::array<uint32_t, 2> mask_{};
    std::array<uint32_t, 2> clear_{};
    std::array<uint32_t, 2> status_{};
    bool camif_enabled_          = false;
    bool camif_stop_at_boundary_ = false;
    bool frame_active_           = false;
    bool reg_update_pending_     = false;
};

}
