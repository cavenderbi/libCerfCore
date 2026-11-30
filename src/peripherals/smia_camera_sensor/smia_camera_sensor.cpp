#include "smia_camera_sensor.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr uint16_t kRegModelIdHigh    = 0x0000u;
constexpr uint16_t kRegModelIdLow     = 0x0001u;
constexpr uint16_t kRegManufacturerId = 0x0003u;
constexpr uint16_t kRegSoftwareReset  = 0x0103u;

constexpr uint16_t kRegRevisionMajor     = 0x0002u;
constexpr uint16_t kRegSmiaVersion       = 0x0004u;
constexpr uint16_t kRegRevisionMinor     = 0x0010u;
constexpr uint16_t kRegSensorFirmware    = 0x001Au;
constexpr uint16_t kRegSerialNumberFirst = 0x001Cu;
constexpr uint16_t kRegSerialNumberLast  = 0x001Fu;
constexpr uint8_t  kIdentificationStub   = 0x00u;

constexpr bool IdentificationStubRegister(uint16_t reg) {
    return reg == kRegRevisionMajor || reg == kRegSmiaVersion ||
           (reg >= kRegRevisionMinor && reg <= kRegSensorFirmware) ||
           (reg >= kRegSerialNumberFirst && reg <= kRegSerialNumberLast);
}

constexpr uint16_t kRegTransferControl  = 0x0A00u;
constexpr uint16_t kRegTransferStatus   = 0x0A01u;
constexpr uint16_t kRegTransferPage     = 0x0A02u;
constexpr uint16_t kRegTransferReserved = 0x0A03u;
constexpr uint16_t kRegTransferData     = 0x0A04u;
constexpr uint16_t kRegTransfer2First   = 0x0A44u;
constexpr uint16_t kRegTransfer2End     = 0x0A88u;

constexpr uint8_t kTransferEnable     = 1u << 0;
constexpr uint8_t kTransferWrite      = 1u << 1;
constexpr uint8_t kTransferErrorClear = 1u << 2;
constexpr uint8_t kTransferReadReady  = 1u << 0;
constexpr uint8_t kTransferWriteReady = 1u << 1;
constexpr uint8_t kNvmFill            = 0x00u;

constexpr uint8_t kIndexBytes = 2u;

constexpr uint16_t kRegModeSelect           = 0x0100u;
constexpr uint16_t kRegGroupedParameterHold = 0x0104u;
constexpr uint16_t kRegVtPixClkDiv          = 0x0300u;
constexpr uint16_t kRegVtSysClkDiv          = 0x0302u;
constexpr uint16_t kRegPrePllClkDiv         = 0x0304u;
constexpr uint16_t kRegPllMultiplier        = 0x0306u;
constexpr uint16_t kRegFrameLengthLines     = 0x0340u;
constexpr uint16_t kRegLineLengthPck        = 0x0342u;
constexpr uint16_t kRegYOutputSize          = 0x034Eu;

constexpr uint16_t kRegFastStandbyCtrl = 0x0106u;

constexpr uint8_t  kModeStreaming          = 1u << 0;
constexpr uint8_t  kGroupedHold            = 1u << 0;
constexpr uint8_t  kStandbyCompleteFrames  = 0u;
constexpr uint8_t  kStandbyImmediate       = 1u;
constexpr uint64_t kUnprogrammedPixelRate  = 1u;

}

void SmiaCameraSensor::OnReady() {
    clock_       = &emu_.Get<GuestCycleClock>();
    start_event_ = clock_->Add([this] { StartFrame(); });
    end_event_   = clock_->Add([this] { EndFrame(); });
    pixels_.Attach(kUnprogrammedPixelRate, kUnprogrammedPixelRate);
    clock_->RegisterRateListener([this] {
        pixels_.Rescale();
        Rearm();
    });
    PowerOn();
}

void SmiaCameraSensor::PowerOn() {
    index_         = 0u;
    pending_index_ = 0u;
    index_bytes_   = 0u;
    index_valid_   = false;
    setup_.fill(0u);
    setup_written_.fill(0u);
    manufacturer_.fill(0u);
    manufacturer_written_.fill(0u);
    transfer_data_.fill(0u);
    transfer_control_ = 0u;
    transfer_status_  = 0u;
    transfer_page_    = 0u;
    timing_           = {};
    StopStream();
}

void SmiaCameraSensor::StopStream() {
    streaming_   = false;
    end_pending_ = false;
    Rearm();
}

void SmiaCameraSensor::Rearm() {
    if (streaming_) {
        pixels_.ArmAt(start_event_, next_start_tick_);
    } else {
        clock_->Disarm(start_event_);
    }
    if (end_pending_) {
        pixels_.ArmAt(end_event_, end_tick_);
    } else {
        clock_->Disarm(end_event_);
    }
}

bool SmiaCameraSensor::LineTick(uint32_t line, uint64_t& tick) const {
    if (!end_pending_ || line >= timing_.lines) return false;
    tick = frame_start_tick_ + line * timing_.line_pixels;
    return true;
}

bool SmiaCameraSensor::MatchesAddress(uint8_t slave_addr) const {
    return slave_addr == DeviceAddress();
}

void SmiaCameraSensor::TxnStart(uint8_t) {
    if (index_bytes_ != 0u && index_bytes_ != kIndexBytes) {
        emu_.Get<Fatal>().Die("SMIA camera sensor: transfer started after %u of %u index bytes",
                              index_bytes_, kIndexBytes);
    }
    index_bytes_ = 0u;
}

bool SmiaCameraSensor::TxnWriteByte(uint8_t, uint8_t byte) {
    if (index_bytes_ < kIndexBytes) {
        pending_index_ = static_cast<uint16_t>((pending_index_ << 8) | byte);
        if (++index_bytes_ == kIndexBytes) {
            index_       = pending_index_;
            index_valid_ = true;
        }
        return true;
    }
    WriteRegister(index_++, byte);
    return true;
}

uint8_t SmiaCameraSensor::TxnReadByte(uint8_t) {
    if (!index_valid_ || (index_bytes_ != 0u && index_bytes_ != kIndexBytes)) {
        emu_.Get<Fatal>().Die("SMIA camera sensor: register read with no index written");
    }
    return ReadRegister(index_++);
}

uint8_t* SmiaCameraSensor::Storage(uint16_t reg, uint8_t*& written) {
    if (reg >= kSetupFirst && reg < kSetupFirst + kSetupBytes) {
        written = &setup_written_[reg - kSetupFirst];
        return &setup_[reg - kSetupFirst];
    }
    if (reg >= kManufacturerFirst && reg < kManufacturerFirst + kManufacturerBytes) {
        written = &manufacturer_written_[reg - kManufacturerFirst];
        return &manufacturer_[reg - kManufacturerFirst];
    }
    written = nullptr;
    return nullptr;
}

uint8_t SmiaCameraSensor::ReadRegister(uint16_t reg) {
    switch (reg) {
    case kRegModelIdHigh:     return static_cast<uint8_t>(ModelId() >> 8);
    case kRegModelIdLow:      return static_cast<uint8_t>(ModelId());
    case kRegManufacturerId:  return ManufacturerId();
    case kRegTransferControl: return transfer_control_;
    case kRegTransferStatus:  return transfer_status_;
    case kRegTransferPage:    return transfer_page_;
    }
    if (reg >= kRegTransferData && reg < kRegTransferData + kTransferDataBytes) {
        return transfer_data_[reg - kRegTransferData];
    }
    if (IdentificationStubRegister(reg)) return kIdentificationStub;
    const bool special = reg == kRegSoftwareReset || reg == kRegTransferReserved ||
                         (reg >= kRegTransfer2First && reg < kRegTransfer2End);
    uint8_t* written = nullptr;
    uint8_t* value   = special ? nullptr : Storage(reg, written);
    if (value != nullptr && *written != 0u) return *value;
    emu_.Get<Fatal>().Die("SMIA camera sensor: read of register 0x%04X is not modeled", reg);
}

void SmiaCameraSensor::WriteRegister(uint16_t reg, uint8_t value) {
    switch (reg) {
    case kRegTransferControl: WriteTransferControl(value); return;
    case kRegTransferPage:    transfer_page_ = value; return;
    }
    if (reg >= kRegTransferData && reg < kRegTransferData + kTransferDataBytes) {
        transfer_data_[reg - kRegTransferData] = value;
        return;
    }
    if (reg == kRegModeSelect) WriteModeSelect(value);
    const bool special = reg == kRegSoftwareReset || reg == kRegTransferStatus ||
                         reg == kRegTransferReserved ||
                         (reg >= kRegTransfer2First && reg < kRegTransfer2End);
    uint8_t* written = nullptr;
    uint8_t* slot    = special ? nullptr : Storage(reg, written);
    if (slot == nullptr) {
        emu_.Get<Fatal>().Die("SMIA camera sensor: write of 0x%02X to register 0x%04X is not "
                              "modeled", value, reg);
    }
    *slot    = value;
    *written = 1u;
}

void SmiaCameraSensor::WriteModeSelect(uint8_t value) {
    if ((value & ~kModeStreaming) != 0u) {
        emu_.Get<Fatal>().Die("SMIA camera sensor: mode_select 0x%02X is not modeled", value);
    }
    const bool stream = value == kModeStreaming;
    if (stream == streaming_) return;
    streaming_ = stream;
    bool aborted = false;
    if (stream) {
        LatchTiming();
        next_start_tick_ = pixels_.Now();
    } else {
        const uint8_t standby = setup_[kRegFastStandbyCtrl - kSetupFirst];
        if (standby == kStandbyImmediate) {
            aborted      = end_pending_;
            end_pending_ = false;
        } else if (standby != kStandbyCompleteFrames) {
            emu_.Get<Fatal>().Die("SMIA camera sensor: fast_standby_ctrl 0x%02X is not modeled", standby);
        }
    }
    Rearm();
    if (aborted) frame_listeners_.Call(SmiaFrameEdge::kAbort);
}

uint16_t SmiaCameraSensor::SetupWord(uint16_t reg) const {
    return static_cast<uint16_t>((setup_[reg - kSetupFirst] << 8) | setup_[reg + 1u - kSetupFirst]);
}

void SmiaCameraSensor::LatchTiming() {
    const uint32_t ext_hz = external_clock_hz_();
    const uint32_t pix    = SetupWord(kRegVtPixClkDiv);
    const uint32_t sys    = SetupWord(kRegVtSysClkDiv);
    const uint32_t pre    = SetupWord(kRegPrePllClkDiv);
    const uint32_t mul    = SetupWord(kRegPllMultiplier);
    const uint32_t fll    = SetupWord(kRegFrameLengthLines);
    const uint32_t llp    = SetupWord(kRegLineLengthPck);
    const uint32_t lines  = SetupWord(kRegYOutputSize);
    if (ext_hz == 0u || pix == 0u || sys == 0u || pre == 0u || mul == 0u || llp == 0u || lines == 0u ||
        fll < lines) {
        emu_.Get<Fatal>().Die("SMIA camera sensor: stream timing ext_clk %u Hz pre %u mul %u sys %u pix %u "
                              "frame_length %u line_length %u y_output %u is not modeled",
                              ext_hz, pre, mul, sys, pix, fll, llp, lines);
    }
    pixels_.SetOscRate(static_cast<uint64_t>(ext_hz) * mul, static_cast<uint64_t>(pre) * sys * pix);
    timing_.frame_pixels  = static_cast<uint64_t>(fll) * llp;
    timing_.active_pixels = static_cast<uint64_t>(lines) * llp;
    timing_.line_pixels   = llp;
    timing_.lines         = lines;
}

void SmiaCameraSensor::StartFrame() {
    if ((setup_[kRegGroupedParameterHold - kSetupFirst] & kGroupedHold) == 0u || timing_.frame_pixels == 0u) {
        LatchTiming();
    }
    frame_start_tick_ = next_start_tick_;
    next_start_tick_  = frame_start_tick_ + timing_.frame_pixels;
    end_tick_         = frame_start_tick_ + timing_.active_pixels;
    end_pending_      = true;
    Rearm();
    frame_listeners_.Call(SmiaFrameEdge::kStart);
}

void SmiaCameraSensor::EndFrame() {
    end_pending_ = false;
    frame_listeners_.Call(SmiaFrameEdge::kEnd);
}

void SmiaCameraSensor::WriteTransferControl(uint8_t value) {
    if ((value & ~(kTransferEnable | kTransferWrite | kTransferErrorClear)) != 0u) {
        emu_.Get<Fatal>().Die("SMIA camera sensor: data transfer control 0x%02X", value);
    }
    transfer_control_ = value;
    if ((value & kTransferEnable) == 0u) {
        transfer_status_ = 0u;
        return;
    }
    if ((value & kTransferWrite) != 0u) {
        for (uint8_t byte : transfer_data_) {
            if (byte != kNvmFill) {
                emu_.Get<Fatal>().Die("SMIA camera sensor: NVM page %u write of data the page "
                                      "does not hold", transfer_page_);
            }
        }
        transfer_status_ = kTransferWriteReady;
        return;
    }
    transfer_data_.fill(kNvmFill);
    transfer_status_ = kTransferReadReady;
}

void SmiaCameraSensor::SaveState(StateWriter& w) {
    w.Write<uint16_t>("smia_index", index_);
    w.Write<uint16_t>("smia_pending_index", pending_index_);
    w.Write<uint8_t>("smia_index_bytes", index_bytes_);
    w.Write<uint8_t>("smia_index_valid", index_valid_ ? 1u : 0u);
    w.Write("smia_setup", setup_);
    w.Write("smia_setup_written", setup_written_);
    w.Write("smia_manufacturer", manufacturer_);
    w.Write("smia_manufacturer_written", manufacturer_written_);
    w.Write("smia_transfer_data", transfer_data_);
    w.Write<uint8_t>("smia_transfer_control", transfer_control_);
    w.Write<uint8_t>("smia_transfer_status", transfer_status_);
    w.Write<uint8_t>("smia_transfer_page", transfer_page_);
    pixels_.Save(w, "smia_pixel_clock_");
    w.Write<uint64_t>("smia_frame_pixels", timing_.frame_pixels);
    w.Write<uint64_t>("smia_active_pixels", timing_.active_pixels);
    w.Write<uint64_t>("smia_line_pixels", timing_.line_pixels);
    w.Write<uint32_t>("smia_output_lines", timing_.lines);
    w.Write<uint8_t>("smia_streaming", streaming_ ? 1u : 0u);
    w.Write<uint8_t>("smia_frame_end_pending", end_pending_ ? 1u : 0u);
    w.Write<uint64_t>("smia_frame_start_tick", frame_start_tick_);
    w.Write<uint64_t>("smia_next_frame_start_tick", next_start_tick_);
    w.Write<uint64_t>("smia_frame_end_tick", end_tick_);
}

void SmiaCameraSensor::RestoreState(StateReader& r) {
    uint8_t valid = 0u;
    r.Read("smia_index", index_);
    r.Read("smia_pending_index", pending_index_);
    r.Read("smia_index_bytes", index_bytes_);
    r.Read("smia_index_valid", valid);
    r.Read("smia_setup", setup_);
    r.Read("smia_setup_written", setup_written_);
    r.Read("smia_manufacturer", manufacturer_);
    r.Read("smia_manufacturer_written", manufacturer_written_);
    r.Read("smia_transfer_data", transfer_data_);
    r.Read("smia_transfer_control", transfer_control_);
    r.Read("smia_transfer_status", transfer_status_);
    r.Read("smia_transfer_page", transfer_page_);
    uint8_t streaming   = 0u;
    uint8_t end_pending = 0u;
    pixels_.Restore(r, "smia_pixel_clock_");
    r.Read("smia_frame_pixels", timing_.frame_pixels);
    r.Read("smia_active_pixels", timing_.active_pixels);
    r.Read("smia_line_pixels", timing_.line_pixels);
    r.Read("smia_output_lines", timing_.lines);
    r.Read("smia_streaming", streaming);
    r.Read("smia_frame_end_pending", end_pending);
    r.Read("smia_frame_start_tick", frame_start_tick_);
    r.Read("smia_next_frame_start_tick", next_start_tick_);
    r.Read("smia_frame_end_tick", end_tick_);
    index_valid_ = valid != 0u;
    streaming_   = streaming != 0u;
    end_pending_ = end_pending != 0u;
}

void SmiaCameraSensor::PostRestore() { Rearm(); }

}
