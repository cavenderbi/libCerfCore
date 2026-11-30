#include "msm8255_vfe.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include "msm8255_vfe_bus.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include "../../peripherals/peripheral_dispatcher.h"
#include <cerfcore/state/state_stream.h>
#include "../irq_controller.h"
#include <cerfcore/socs/guest_cpu_reset.h>

namespace cerfcore {

namespace {

using namespace msm8255_vfe;

constexpr uint32_t kCamifCommandBits = kCamifCommandModeMask | kCamifClearStatus;

bool BusPmStats(uint32_t off) {
    return off >= kRegBusPmStatsFirst && off <= kRegBusPmStatsLast && (off % 4u) == 0u;
}

bool GuestConfig(uint32_t off) {
    if ((off % 4u) != 0u) return false;
    for (const ConfigRun& run : kGuestConfigRuns) {
        if (off >= run.first && off <= run.last) return true;
    }
    return false;
}

bool BufferAddress(uint32_t off) {
    if (off >= kRegImageMaster0 && off < kRegImageMaster0 + kImageMasters * kImageMasterStride) {
        const uint32_t field = (off - kRegImageMaster0) % kImageMasterStride;
        return field == kMasterPing || field == kMasterPong;
    }
    if (off >= kRegStatsMaster0 && off < kRegStatsMaster0 + kStatsMasters * kStatsMasterStride) {
        const uint32_t field = (off - kRegStatsMaster0) % kStatsMasterStride;
        return field == kStatsPing || field == kStatsPong;
    }
    return false;
}

bool Framedrop(uint32_t off) { return off >= kRegFramedropEncYCfg && off <= kRegFramedropViewCbcrPattern; }

bool WriteOnlyNoEffect(uint32_t off) {
    return BusPmStats(off) || off == kRegBusPmCmd || off == kRegDmiCfg || off == kRegDmiAddr || off == kRegDmiDataLo;
}

bool GuestReadback(uint32_t off) {
    if (BufferAddress(off)) return true;
    return off >= kRegImageMaster0 && off < kRegImageMaster0 + kImageMasters * kImageMasterStride &&
           (off - kRegImageMaster0) % kImageMasterStride == kMasterCfg;
}

}

REGISTER_SERVICE(Msm8255Vfe);

bool Msm8255Vfe::ShouldRegister() {
    return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
}

void Msm8255Vfe::OnReady() {
    bus_   = &emu_.Get<Msm8255VfeBus>();
    clock_ = &emu_.Get<GuestCycleClock>();
    for (uint32_t i = 0; i < kEpochCount; ++i) epoch_event_[i] = clock_->Add([this, i] { EpochReached(i); });
    emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) {
        ResetState();
        PublishLine();
    });
    emu_.Get<PeripheralDispatcher>().Register(this);
}

uint32_t Msm8255Vfe::ReadWord(uint32_t addr) {
    const uint32_t off = addr - kVfeBase;
    if (BusPmStats(off)) return kBusPmStatsStub;
    if (GuestReadback(off)) return pending_[off / 4u];
    switch (off) {
    case kRegHwVersion:         return kHwVersion;
    case kRegIrqStatus0:        return status_[0];
    case kRegIrqStatus1:        return status_[1];
    case kRegBusPingPongStatus: return bus_->PingPongStatus();
    case kRegBpcFrameInfo:
    case kRegAsfFrameInfo:      return kUniformFrameInfo;
    default:                    HaltUnsupportedAccess("ReadWord", addr, 0);
    }
}

void Msm8255Vfe::WriteWord(uint32_t addr, uint32_t value) {
    const uint32_t off = addr - kVfeBase;
    if (WriteOnlyNoEffect(off)) return;
    if (GuestConfig(off)) {
        pending_[off / 4u] = value;
        if (BufferAddress(off)) config_[off / 4u] = value;
        if (Framedrop(off)) framedrop_written_ = true;
        return;
    }
    switch (off) {
    case kRegBusCmd:
        if ((value & ~kBusCmdReloadMasters) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
        bus_->Reload(value);
        break;
    case kRegGlobalReset: WriteGlobalReset(addr, value); break;
    case kRegAxiCmd:      WriteAxiCmd(addr, value); break;
    case kRegTestGenCmd:  WriteTestGenCmd(addr, value); break;
    case kRegIrqCmd:
        if (value != kIrqCmdGlobalClear) HaltUnsupportedAccess("WriteWord", addr, value);
        status_[0] &= ~clear_[0];
        status_[1] &= ~clear_[1];
        break;
    case kRegCamifCommand: WriteCamifCommand(addr, value); break;
    case kRegRegUpdateCmd:
        if (value != kRegUpdateTrigger) HaltUnsupportedAccess("WriteWord", addr, value);
        reg_update_pending_ = true;
        break;
    case kRegIrqMask0:  mask_[0] = value; break;
    case kRegIrqMask1:  mask_[1] = value; break;
    case kRegIrqClear0: clear_[0] = value; break;
    case kRegIrqClear1: clear_[1] = value; break;
    default:            HaltUnsupportedAccess("WriteWord", addr, value);
    }
    PublishLine();
}

void Msm8255Vfe::WriteCamifCommand(uint32_t addr, uint32_t value) {
    if ((value & ~kCamifCommandBits) != 0u) HaltUnsupportedAccess("WriteWord", addr, value);
    switch (value & kCamifCommandModeMask) {
    case kCamifStart:
        camif_enabled_          = true;
        camif_stop_at_boundary_ = false;
        bus_->ResetFramedrop();
        break;
    case kCamifStopImmediately:
        camif_enabled_          = false;
        camif_stop_at_boundary_ = false;
        frame_active_           = false;
        DisarmEpochs();
        break;
    case kCamifStopAtBoundary: camif_stop_at_boundary_ = camif_enabled_; break;
    default:                   HaltUnsupportedAccess("WriteWord", addr, value);
    }
}

void Msm8255Vfe::WriteGlobalReset(uint32_t addr, uint32_t value) {
    if (value == kResetUponResetCmd) {
        config_.fill(0u);
        pending_.fill(0u);
    } else if (value != kResetUponStopCmd) {
        HaltUnsupportedAccess("WriteWord", addr, value);
    }
    ResetModules();
    status_[1] |= kIrqStatus1ResetAck;
}

void Msm8255Vfe::WriteAxiCmd(uint32_t addr, uint32_t value) {
    if (value == kAxiHalt) {
        axi_halted_ = true;
        status_[1] |= kIrqStatus1AxiHaltAck;
    } else if (value == kAxiHaltClear) {
        axi_halted_ = false;
    } else {
        HaltUnsupportedAccess("WriteWord", addr, value);
    }
}

void Msm8255Vfe::WriteTestGenCmd(uint32_t addr, uint32_t value) {
    if (value == kTestGenGo) emu_.Get<Fatal>().Die("msm8255 vfe: test generator start is not modeled");
    if (value != kTestGenStop) HaltUnsupportedAccess("WriteWord", addr, value);
}

void Msm8255Vfe::FrameStart() {
    if (!camif_enabled_) return;
    frame_active_ = true;
    if (reg_update_pending_) {
        reg_update_pending_ = false;
        config_             = pending_;
        status_[0] |= kIrq0RegUpdate;
        if (framedrop_written_) {
            framedrop_written_ = false;
            bus_->ResetFramedrop();
        }
    }
    status_[0] |= kIrq0CamifSof;
    ArmEpochs();
    PublishLine();
}

void Msm8255Vfe::FrameEnd() {
    if (!frame_active_) return;
    frame_active_ = false;
    DisarmEpochs();
    status_[0] |= kIrq0CamifEof;
    if (!axi_halted_) status_[0] |= bus_->CompleteFrame(config_);
    if (camif_stop_at_boundary_) {
        camif_enabled_          = false;
        camif_stop_at_boundary_ = false;
    }
    PublishLine();
}

void Msm8255Vfe::FrameAbort() {
    frame_active_ = false;
    DisarmEpochs();
}

void Msm8255Vfe::ArmEpochs() {
    const uint32_t lines = config_[kRegCamifEpochLines / 4u];
    for (uint32_t i = 0; i < kEpochCount; ++i) {
        const uint32_t line = (lines >> (kEpochLineStride * i)) & kEpochLineMask;
        epoch_pending_[i]   = camif_input_->LineTick(line, epoch_tick_[i]) ? 1u : 0u;
    }
    RetimeEpochs();
}

void Msm8255Vfe::RetimeEpochs() {
    for (uint32_t i = 0; i < kEpochCount; ++i) {
        if (epoch_pending_[i] != 0u) {
            clock_->Arm(epoch_event_[i], camif_input_->CycleOfTick(epoch_tick_[i]));
        } else {
            clock_->Disarm(epoch_event_[i]);
        }
    }
}

void Msm8255Vfe::DisarmEpochs() {
    epoch_pending_.fill(0u);
    for (GuestCycleClock::Event* event : epoch_event_) clock_->Disarm(event);
}

void Msm8255Vfe::EpochReached(uint32_t epoch) {
    epoch_pending_[epoch] = 0u;
    status_[0] |= 1u << (kIrq0EpochFirstBit + epoch);
    PublishLine();
}

void Msm8255Vfe::SaveState(StateWriter& w) {
    w.Write("vfe_latched_config_registers", config_);
    w.Write("vfe_written_config_registers", pending_);
    w.Write("vfe_irq_mask", mask_);
    w.Write("vfe_irq_clear", clear_);
    w.Write("vfe_irq_status", status_);
    w.Write<uint8_t>("vfe_camif_enabled", camif_enabled_ ? 1u : 0u);
    w.Write<uint8_t>("vfe_camif_stop_at_boundary", camif_stop_at_boundary_ ? 1u : 0u);
    w.Write<uint8_t>("vfe_frame_active", frame_active_ ? 1u : 0u);
    w.Write<uint8_t>("vfe_reg_update_pending", reg_update_pending_ ? 1u : 0u);
    w.Write("vfe_epoch_pending", epoch_pending_);
    w.Write("vfe_epoch_sensor_tick", epoch_tick_);
    w.Write<uint8_t>("vfe_axi_halted", axi_halted_ ? 1u : 0u);
    w.Write<uint8_t>("vfe_framedrop_written", framedrop_written_ ? 1u : 0u);
    bus_->SaveState(w);
}

void Msm8255Vfe::RestoreState(StateReader& r) {
    uint8_t camif_enabled = 0u, stop_at_boundary = 0u, frame_active = 0u, reg_update_pending = 0u;
    r.Read("vfe_latched_config_registers", config_);
    r.Read("vfe_written_config_registers", pending_);
    r.Read("vfe_irq_mask", mask_);
    r.Read("vfe_irq_clear", clear_);
    r.Read("vfe_irq_status", status_);
    r.Read("vfe_camif_enabled", camif_enabled);
    r.Read("vfe_camif_stop_at_boundary", stop_at_boundary);
    r.Read("vfe_frame_active", frame_active);
    r.Read("vfe_reg_update_pending", reg_update_pending);
    uint8_t axi_halted = 0u, framedrop_written = 0u;
    r.Read("vfe_epoch_pending", epoch_pending_);
    r.Read("vfe_epoch_sensor_tick", epoch_tick_);
    r.Read("vfe_axi_halted", axi_halted);
    r.Read("vfe_framedrop_written", framedrop_written);
    bus_->RestoreState(r);
    camif_enabled_          = camif_enabled != 0u;
    camif_stop_at_boundary_ = stop_at_boundary != 0u;
    frame_active_           = frame_active != 0u;
    reg_update_pending_     = reg_update_pending != 0u;
    axi_halted_             = axi_halted != 0u;
    framedrop_written_      = framedrop_written != 0u;
}

void Msm8255Vfe::PostRestore() {
    RetimeEpochs();
    PublishLine();
}

void Msm8255Vfe::ResetModules() {
    camif_enabled_          = false;
    camif_stop_at_boundary_ = false;
    frame_active_           = false;
    reg_update_pending_     = false;
    axi_halted_             = false;
    framedrop_written_      = false;
    DisarmEpochs();
    bus_->Reset();
}

void Msm8255Vfe::ResetState() {
    config_.fill(0u);
    pending_.fill(0u);
    mask_   = {0u, 0u};
    clear_  = {0u, 0u};
    status_ = {0u, 0u};
    ResetModules();
}

void Msm8255Vfe::PublishLine() {
    auto& vic = emu_.Get<IrqController>();
    if ((status_[0] & mask_[0]) != 0u || (status_[1] & mask_[1]) != 0u) {
        vic.AssertIrq(kVicLine);
    } else {
        vic.DeAssertIrq(kVicLine);
    }
}

}
