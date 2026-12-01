#include "sdio_card_base.h"

#include "mmc_slots.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

using namespace cerf_sdio;

namespace {

constexpr uint32_t kCardReady       = 1u << 31;
constexpr uint32_t kFunctionsShift  = 28u;
constexpr uint32_t kOcrMask         = 0x00FFFFFFu;

constexpr uint32_t kArgWrite        = 1u << 31;
constexpr uint32_t kArgFunctionShift = 28u;
constexpr uint32_t kArgFunctionMask = 0x7u;
constexpr uint32_t kArgRaw          = 1u << 27;
constexpr uint32_t kArgBlockMode    = 1u << 27;
constexpr uint32_t kArgIncrement    = 1u << 26;
constexpr uint32_t kArgAddrShift    = 9u;
constexpr uint32_t kArgAddrMask     = 0x1FFFFu;
constexpr uint32_t kArgDataMask     = 0xFFu;
constexpr uint32_t kArgCountMask    = 0x1FFu;
constexpr uint32_t kByteModeMaxCount = 512u;

constexpr uint32_t kFlagFunctionNumber = 1u << 1;
constexpr uint32_t kFlagStateShift     = 4u;
constexpr uint32_t kIoStateDis = 0u;
constexpr uint32_t kIoStateCmd = 1u;
constexpr uint32_t kIoStateTrn = 2u;

constexpr uint32_t kStatusStateShift   = 9u;
constexpr uint32_t kIoOnlyCurrentState = 0xFu;

constexpr uint16_t kAssignedRca = 0x0001u;

constexpr uint32_t kCccrEnd           = 0x100u;
constexpr uint32_t kCccrRevision      = 0x00u;
constexpr uint32_t kCccrSdRevision    = 0x01u;
constexpr uint32_t kCccrIoEnable      = 0x02u;
constexpr uint32_t kCccrIoReady       = 0x03u;
constexpr uint32_t kCccrIntEnable     = 0x04u;
constexpr uint32_t kCccrIntPending    = 0x05u;
constexpr uint32_t kCccrIoAbort       = 0x06u;
constexpr uint32_t kCccrBusControl    = 0x07u;
constexpr uint32_t kCccrCapability    = 0x08u;
constexpr uint32_t kCccrCisPointer    = 0x09u;
constexpr uint32_t kCccrBusSuspend    = 0x0Cu;
constexpr uint32_t kCccrFunctionSelect = 0x0Du;
constexpr uint32_t kCccrExecFlags     = 0x0Eu;
constexpr uint32_t kCccrReadyFlags    = 0x0Fu;
constexpr uint32_t kCccrBlockSizeLow  = 0x10u;
constexpr uint32_t kCccrBlockSizeHigh = 0x11u;
constexpr uint32_t kCccrPowerControl  = 0x12u;
constexpr uint32_t kCccrHighSpeed     = 0x13u;
constexpr uint32_t kCccrVendorFirst   = 0xF0u;

constexpr uint8_t kHighSpeedSupport   = 1u << 0;
constexpr uint8_t kHighSpeedEnable    = 1u << 1;
constexpr uint8_t kCapabilityE4mi     = 1u << 5;
constexpr uint8_t kMasterPowerSupport = 1u << 0;
constexpr uint8_t kMasterPowerEnable  = 1u << 1;

constexpr uint8_t kAbortReset    = 1u << 3;
constexpr uint8_t kAbortSelect   = 0x07u;
constexpr uint8_t kBusWidthMask  = 0x03u;
constexpr uint8_t kBusWidth1     = 0x00u;
constexpr uint8_t kBusWidth4     = 0x02u;
constexpr uint8_t kCdDisable     = 1u << 7;
constexpr uint8_t kIntMaster     = 1u << 0;

constexpr uint32_t kFbrEnd          = 0x800u;
constexpr uint32_t kFbrInterface    = 0x00u;
constexpr uint32_t kFbrExtInterface = 0x01u;
constexpr uint32_t kFbrPower        = 0x02u;
constexpr uint32_t kFbrCisPointer   = 0x09u;
constexpr uint32_t kFbrCsaPointer   = 0x0Cu;
constexpr uint32_t kFbrCsaWindow    = 0x0Fu;
constexpr uint32_t kFbrBlockSizeLow = 0x10u;
constexpr uint32_t kFbrBlockSizeHigh = 0x11u;

uint8_t PointerByte(uint32_t pointer, uint32_t index) {
    return static_cast<uint8_t>(pointer >> (8u * index));
}

}

MmcCommandResult SdioCardBase::Command(uint8_t index, uint32_t argument,
                                       uint32_t response[4]) {
    if (!Powered()) return MmcCommandResult::NoResponse;
    switch (index) {
    case kCmdGoIdleState:
    case kCmdSendIfCond:
    case kCmdAppCmd:
    case kAcmdSdSendOpCond:
        return MmcCommandResult::NoResponse;
    case kCmdIoSendOpCond: {
        const uint32_t ocr = argument & kOcrMask;
        if (ocr != 0u) {
            if ((ocr & OperatingConditions()) == 0u) Unmodeled("CMD5 voltage window", 0u, 0u, ocr);
            if (state_ == State::Init) state_ = State::Ready;
        }
        response[0] = (state_ != State::Init ? kCardReady : 0u) |
                      (FunctionCount() << kFunctionsShift) | OperatingConditions();
        return MmcCommandResult::Short;
    }
    case kCmdSetRelativeAddr:
        if (state_ != State::Ready && state_ != State::Standby) {
            Unmodeled("CMD3 outside ready and standby", 0u, 0u, argument);
        }
        rca_   = kAssignedRca;
        state_ = State::Standby;
        response[0] = static_cast<uint32_t>(rca_) << 16;
        return MmcCommandResult::Short;
    case kCmdSelectCard:
        if ((argument >> 16) != rca_ || rca_ == 0u) {
            if (state_ == State::Command) state_ = State::Standby;
            return MmcCommandResult::NoResponse;
        }
        if (state_ != State::Standby && state_ != State::Command) {
            Unmodeled("CMD7 outside standby", 0u, 0u, argument);
        }
        state_ = State::Command;
        response[0] = kIoOnlyCurrentState << kStatusStateShift;
        return MmcCommandResult::Short;
    case kCmdIoRwDirect:
        response[0] = Direct(argument);
        return MmcCommandResult::Short;
    case kCmdIoRwExtended:
        return Extended(argument, response);
    default:
        break;
    }
    Unmodeled("command", 0u, index, argument);
}

uint32_t SdioCardBase::Direct(uint32_t argument) {
    const uint32_t function = (argument >> kArgFunctionShift) & kArgFunctionMask;
    const uint32_t addr     = (argument >> kArgAddrShift) & kArgAddrMask;
    if (function > FunctionCount()) return R5(0u) | (kFlagFunctionNumber << 8);
    if ((argument & kArgWrite) == 0u) return R5(ReadByte(function, addr));
    const auto value = static_cast<uint8_t>(argument & kArgDataMask);
    WriteByte(function, addr, value);
    return R5((argument & kArgRaw) != 0u ? ReadByte(function, addr) : value);
}

MmcCommandResult SdioCardBase::Extended(uint32_t argument, uint32_t response[4]) {
    const uint32_t function = (argument >> kArgFunctionShift) & kArgFunctionMask;
    const uint32_t count    = argument & kArgCountMask;
    if (state_ != State::Command) Unmodeled("CMD53 outside command state", function, 0u, argument);
    if (function > FunctionCount()) {
        response[0] = R5(0u) | (kFlagFunctionNumber << 8);
        return MmcCommandResult::Short;
    }
    if ((argument & kArgBlockMode) != 0u) {
        if (count == 0u) Unmodeled("CMD53 infinite block count", function, 0u, argument);
        ext_block_       = BlockSize(function);
        ext_blocks_left_ = count;
        if (ext_block_ == 0u) Unmodeled("CMD53 block mode with block size 0", function, 0u, argument);
    } else {
        ext_block_       = count == 0u ? kByteModeMaxCount : count;
        ext_blocks_left_ = 1u;
    }
    ext_write_     = (argument & kArgWrite) != 0u;
    ext_increment_ = (argument & kArgIncrement) != 0u;
    ext_function_  = function;
    ext_addr_      = (argument >> kArgAddrShift) & kArgAddrMask;
    response[0]    = R5(0u);
    state_         = State::Transfer;
    if (!ext_write_) FillReadBlock();
    return MmcCommandResult::Short;
}

void SdioCardBase::FillReadBlock() {
    read_data_.resize(ext_block_);
    if (ext_function_ == 0u) {
        for (uint32_t i = 0; i < ext_block_; ++i) {
            read_data_[i] = ReadCommon(ext_addr_);
            if (ext_increment_) ++ext_addr_;
        }
        return;
    }
    ReadFunctionBlock(ext_function_, ext_addr_, ext_increment_, read_data_.data(), ext_block_);
    if (ext_increment_) ext_addr_ += ext_block_;
}

void SdioCardBase::ReadFunctionBlock(uint32_t function, uint32_t addr, bool increment,
                                     uint8_t* out, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; ++i) {
        out[i] = ReadFunction(function, addr);
        if (increment) ++addr;
    }
}

void SdioCardBase::WriteFunctionBlock(uint32_t function, uint32_t addr, bool increment,
                                      const uint8_t* data, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; ++i) {
        WriteFunction(function, addr, data[i]);
        if (increment) ++addr;
    }
}

void SdioCardBase::NextBlock() {
    if (state_ != State::Transfer || ext_write_ || ext_blocks_left_ <= 1u) {
        Unmodeled("read block past the CMD53 count", ext_function_, ext_addr_, ext_blocks_left_);
    }
    --ext_blocks_left_;
    FillReadBlock();
}

void SdioCardBase::EndDataPhase() {
    if (state_ == State::Transfer) {
        state_ = State::Command;
        if (!ext_write_ && ext_function_ != 0u) TransferEnded(ext_function_, false);
    }
    read_data_.clear();
}

void SdioCardBase::ReceiveBlock(const uint8_t* data, uint32_t bytes) {
    if (state_ != State::Transfer || !ext_write_ || bytes != ext_block_ || ext_blocks_left_ == 0u) {
        Unmodeled("write block outside the CMD53 transfer", ext_function_, ext_addr_, bytes);
    }
    if (ext_function_ == 0u) {
        for (uint32_t i = 0; i < bytes; ++i) {
            WriteCommon(ext_addr_, data[i]);
            if (ext_increment_) ++ext_addr_;
        }
    } else {
        WriteFunctionBlock(ext_function_, ext_addr_, ext_increment_, data, bytes);
        if (ext_increment_) ext_addr_ += bytes;
    }
    if (--ext_blocks_left_ == 0u) {
        state_ = State::Command;
        if (ext_function_ != 0u) TransferEnded(ext_function_, true);
    }
}

uint8_t SdioCardBase::ReadByte(uint32_t function, uint32_t addr) {
    return function == 0u ? ReadCommon(addr) : ReadFunction(function, addr);
}

void SdioCardBase::WriteByte(uint32_t function, uint32_t addr, uint8_t value) {
    if (function == 0u) {
        WriteCommon(addr, value);
    } else {
        WriteFunction(function, addr, value);
    }
}

uint8_t SdioCardBase::ReadCommon(uint32_t addr) {
    if (addr >= kCisBase && addr < kCisEnd) return CisByte(addr);
    if (addr >= kCccrEnd && addr < kFbrEnd) {
        const uint32_t function = addr >> 8;
        const uint32_t reg      = addr & 0xFFu;
        if (function > FunctionCount()) Unmodeled("FBR read", function, addr, 0u);
        switch (reg) {
        case kFbrInterface:
        case kFbrExtInterface:
        case kFbrPower:
            return 0u;
        case kFbrCisPointer:
        case kFbrCisPointer + 1u:
        case kFbrCisPointer + 2u:
            return PointerByte(CisPointer(function), reg - kFbrCisPointer);
        case kFbrCsaPointer:
        case kFbrCsaPointer + 1u:
        case kFbrCsaPointer + 2u:
        case kFbrCsaWindow:
            return 0u;
        case kFbrBlockSizeLow:  return static_cast<uint8_t>(block_size_[function]);
        case kFbrBlockSizeHigh: return static_cast<uint8_t>(block_size_[function] >> 8);
        default: break;
        }
        Unmodeled("FBR read", function, addr, 0u);
    }
    if (addr >= kCccrVendorFirst && addr < kCccrEnd) return ReadVendorCccr(addr);
    switch (addr) {
    case kCccrRevision:       return CccrRevision();
    case kCccrSdRevision:     return SdRevision();
    case kCccrIoEnable:       return io_enable_;
    case kCccrIoReady:        return io_enable_ & FunctionsReady();
    case kCccrIntEnable:      return int_enable_;
    case kCccrIntPending:     return FunctionInterruptsPending();
    case kCccrIoAbort:        return 0u;
    case kCccrBusControl:     return bus_control_;
    case kCccrCapability:     return Capability() | capability_e4mi_;
    case kCccrCisPointer:
    case kCccrCisPointer + 1u:
    case kCccrCisPointer + 2u:
        return PointerByte(CisPointer(0u), addr - kCccrCisPointer);
    case kCccrBusSuspend:
    case kCccrFunctionSelect:
    case kCccrExecFlags:
    case kCccrReadyFlags:
        return 0u;
    case kCccrPowerControl:
        return (SupportsMasterPowerControl() ? kMasterPowerSupport : 0u) | master_power_enabled_;
    case kCccrHighSpeed:
        return (SupportsHighSpeed() ? kHighSpeedSupport : 0u) | high_speed_enabled_;
    case kCccrBlockSizeLow:   return static_cast<uint8_t>(block_size_[0]);
    case kCccrBlockSizeHigh:  return static_cast<uint8_t>(block_size_[0] >> 8);
    default: break;
    }
    Unmodeled("CCCR read", 0u, addr, 0u);
}

void SdioCardBase::WriteCommon(uint32_t addr, uint8_t value) {
    const uint8_t functions = static_cast<uint8_t>(((1u << FunctionCount()) - 1u) << 1);
    if (addr >= kCccrEnd && addr < kFbrEnd) {
        const uint32_t function = addr >> 8;
        const uint32_t reg      = addr & 0xFFu;
        if (function <= FunctionCount() && reg == kFbrBlockSizeLow) {
            block_size_[function] = static_cast<uint16_t>((block_size_[function] & 0xFF00u) | value);
            return;
        }
        if (function <= FunctionCount() && reg == kFbrBlockSizeHigh) {
            block_size_[function] = static_cast<uint16_t>((block_size_[function] & 0x00FFu) | (value << 8));
            return;
        }
        Unmodeled("FBR write", function, addr, value);
    }
    if (addr >= kCccrVendorFirst && addr < kCccrEnd) {
        WriteVendorCccr(addr, value);
        return;
    }
    switch (addr) {
    case kCccrIoEnable:
        if ((value & ~functions) == 0u) {
            io_enable_ = value;
            FunctionsEnabled(value);
            return;
        }
        break;
    case kCccrIntEnable:
        if ((value & ~(functions | kIntMaster)) == 0u) {
            int_enable_ = value;
            SignalInterruptChange();
            return;
        }
        break;
    case kCccrIoAbort:
        if ((value & kAbortReset) != 0u && (value & ~(kAbortReset | kAbortSelect)) == 0u) {
            const uint8_t cd_disable = bus_control_ & kCdDisable;
            Reset();
            bus_control_ = cd_disable;
            return;
        }
        if ((value & ~kAbortSelect) == 0u && state_ != State::Transfer) return;
        break;
    case kCccrBusControl: {
        const uint8_t width = value & kBusWidthMask;
        if ((value & ~(kBusWidthMask | kCdDisable)) == 0u &&
            (width == kBusWidth1 || width == kBusWidth4)) {
            bus_control_ = value;
            return;
        }
        break;
    }
    case kCccrHighSpeed:
        if ((value & ~(kHighSpeedSupport | kHighSpeedEnable)) == 0u) {
            high_speed_enabled_ = SupportsHighSpeed() ? (value & kHighSpeedEnable) : 0u;
            return;
        }
        break;
    case kCccrCapability:
        if ((value & ~kCapabilityE4mi) == Capability()) {
            capability_e4mi_ = value & kCapabilityE4mi;
            return;
        }
        break;
    case kCccrPowerControl:
        if ((value & ~(kMasterPowerSupport | kMasterPowerEnable)) == 0u) {
            master_power_enabled_ = SupportsMasterPowerControl() ? (value & kMasterPowerEnable) : 0u;
            return;
        }
        break;
    case kCccrBlockSizeLow:
        block_size_[0] = static_cast<uint16_t>((block_size_[0] & 0xFF00u) | value);
        return;
    case kCccrBlockSizeHigh:
        block_size_[0] = static_cast<uint16_t>((block_size_[0] & 0x00FFu) | (value << 8));
        return;
    default:
        break;
    }
    Unmodeled("CCCR write", 0u, addr, value);
}

uint32_t SdioCardBase::BlockSize(uint32_t function) const {
    return block_size_[function];
}

uint32_t SdioCardBase::R5(uint8_t data) const {
    uint32_t io_state = kIoStateDis;
    if (state_ == State::Command) io_state = kIoStateCmd;
    if (state_ == State::Transfer) io_state = kIoStateTrn;
    return ((io_state << kFlagStateShift) << 8) | data;
}

void SdioCardBase::Reset() {
    state_        = State::Init;
    rca_          = 0u;
    io_enable_    = 0u;
    int_enable_   = 0u;
    bus_control_  = 0u;
    capability_e4mi_ = 0u;
    high_speed_enabled_ = 0u;
    master_power_enabled_ = 0u;
    block_size_.fill(0u);
    ext_write_ = ext_increment_ = false;
    ext_function_ = ext_addr_ = ext_block_ = ext_blocks_left_ = 0u;
    read_data_.clear();
    ResetFunctions();
    FunctionsEnabled(0u);
    SignalInterruptChange();
}

bool SdioCardBase::InterruptAsserted() const {
    return (int_enable_ & kIntMaster) != 0u && (FunctionInterruptsPending() & int_enable_) != 0u;
}

void SdioCardBase::SignalInterruptChange() {
    emu_.Get<MmcSlots>().SignalInterruptChange(SlotIndex());
}

void SdioCardBase::SaveState(StateWriter& w) {
    w.Write<uint8_t>("sdio_state", static_cast<uint8_t>(state_));
    w.Write<uint16_t>("sdio_rca", rca_);
    w.Write<uint8_t>("sdio_io_enable", io_enable_);
    w.Write<uint8_t>("sdio_int_enable", int_enable_);
    w.Write<uint8_t>("sdio_bus_control", bus_control_);
    w.Write<uint8_t>("sdio_capability_e4mi", capability_e4mi_);
    w.Write<uint8_t>("sdio_high_speed_enabled", high_speed_enabled_);
    w.Write<uint8_t>("sdio_master_power_enabled", master_power_enabled_);
    for (uint16_t size : block_size_) w.Write<uint16_t>("sdio_block_size", size);
    w.Write<uint8_t>("sdio_ext_write", ext_write_ ? 1u : 0u);
    w.Write<uint8_t>("sdio_ext_increment", ext_increment_ ? 1u : 0u);
    w.Write<uint32_t>("sdio_ext_function", ext_function_);
    w.Write<uint32_t>("sdio_ext_addr", ext_addr_);
    w.Write<uint32_t>("sdio_ext_block", ext_block_);
    w.Write<uint32_t>("sdio_ext_blocks_left", ext_blocks_left_);
    w.Write<uint32_t>("sdio_read_bytes", static_cast<uint32_t>(read_data_.size()));
    w.WriteBytes("sdio_read_data", read_data_.data(), read_data_.size());
    SaveFunctions(w);
}

void SdioCardBase::RestoreState(StateReader& r) {
    uint8_t state = 0u, write = 0u, increment = 0u;
    r.Read("sdio_state", state);
    state_ = static_cast<State>(state);
    r.Read("sdio_rca", rca_);
    r.Read("sdio_io_enable", io_enable_);
    r.Read("sdio_int_enable", int_enable_);
    r.Read("sdio_bus_control", bus_control_);
    r.Read("sdio_capability_e4mi", capability_e4mi_);
    r.Read("sdio_high_speed_enabled", high_speed_enabled_);
    r.Read("sdio_master_power_enabled", master_power_enabled_);
    for (uint16_t& size : block_size_) r.Read("sdio_block_size", size);
    r.Read("sdio_ext_write", write);
    r.Read("sdio_ext_increment", increment);
    ext_write_     = write != 0u;
    ext_increment_ = increment != 0u;
    r.Read("sdio_ext_function", ext_function_);
    r.Read("sdio_ext_addr", ext_addr_);
    r.Read("sdio_ext_block", ext_block_);
    r.Read("sdio_ext_blocks_left", ext_blocks_left_);
    uint32_t bytes = 0u;
    r.Read("sdio_read_bytes", bytes);
    read_data_.resize(bytes);
    r.ReadBytes("sdio_read_data", read_data_.data(), read_data_.size());
    RestoreFunctions(r);
}

void SdioCardBase::Unmodeled(const char* what, uint32_t function, uint32_t addr,
                             uint32_t value) const {
    emu_.Get<Fatal>().Die(
        "sdio card in slot %u: %s (function %u, address 0x%05X, value 0x%08X) is not modeled",
        SlotIndex(), what, function, addr, value);
}

}
