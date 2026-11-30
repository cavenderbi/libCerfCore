#include "broadcom_bcm4329_fm.h"

#include "../../core/board_parts.h"
#include "broadcom_bcm4329_bluetooth_part_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint16_t kOpFmI2cAccess = 0xFC15u;
constexpr uint8_t  kStatusSuccess = 0x00u;
constexpr uint8_t  kDirWrite      = 0u;
constexpr uint8_t  kDirRead       = 1u;
constexpr size_t   kAccessHeader  = 2u;
constexpr size_t   kMaxReadBytes  = 255u - 3u - 3u;

constexpr uint8_t kRegRdsSystem    = 0x00u;
constexpr uint8_t kRegFmCtrl       = 0x01u;
constexpr uint8_t kRegRdsCtrl0     = 0x02u;
constexpr uint8_t kRegRdsCtrl1     = 0x03u;
constexpr uint8_t kRegAudioPause   = 0x04u;
constexpr uint8_t kRegAudioCtrl0   = 0x05u;
constexpr uint8_t kRegAudioCtrl1   = 0x06u;
constexpr uint8_t kRegSearchCtrl0  = 0x07u;
constexpr uint8_t kRegSearchCtrl1  = 0x08u;
constexpr uint8_t kRegSearchTune   = 0x09u;
constexpr uint8_t kRegFreq0        = 0x0Au;
constexpr uint8_t kRegFreq1        = 0x0Bu;
constexpr uint8_t kRegAfFreq0      = 0x0Cu;
constexpr uint8_t kRegAfFreq1      = 0x0Du;
constexpr uint8_t kRegCarrier      = 0x0Eu;
constexpr uint8_t kRegRssi         = 0x0Fu;
constexpr uint8_t kRegMask0        = 0x10u;
constexpr uint8_t kRegMask1        = 0x11u;
constexpr uint8_t kRegFlag0        = 0x12u;
constexpr uint8_t kRegFlag1        = 0x13u;
constexpr uint8_t kRegRdsWline     = 0x14u;
constexpr uint8_t kRegBlockBMatch0 = 0x16u;
constexpr uint8_t kRegPiMask1      = 0x1Du;
constexpr uint8_t kRegRdsData      = 0x80u;

constexpr uint8_t kRdsMarkEndByte0 = 0x7Cu;
constexpr uint8_t kRdsMarkEndByteN = 0xFFu;

constexpr uint8_t kWideRegs[] = {0x4Du, 0xF8u, 0xF9u, 0xFBu, 0xFCu, 0xFDu, 0xFEu, 0xFFu};
constexpr uint8_t kRegPcmRoute      = 0x4Du;
constexpr uint8_t kRegVolume        = 0xF8u;
constexpr size_t  kVolumeBytes      = 2u;
constexpr uint8_t kRegSearchMethod  = 0xFCu;
constexpr uint8_t kRegPresetStation = 0xFFu;

constexpr uint8_t kMethodSeek          = 0u;
constexpr uint8_t kMethodScanAll       = 1u;
constexpr uint8_t kMethodNoiseEstimate = 2u;

constexpr uint8_t kSearchInactive = 0u;
constexpr uint8_t kSearchPreset   = 1u;
constexpr uint8_t kSearchAuto     = 2u;

constexpr uint16_t kFlagTuneFinished = 0x0001u;
constexpr uint16_t kFlagTuneFail     = 0x0002u;
constexpr uint8_t  kMask0Modeled     = 0x03u;
constexpr uint8_t  kMask1Modeled     = 0x3Au;

constexpr uint8_t kNoSignal = 0u;

bool StoredRegister(uint8_t reg) {
    switch (reg) {
    case kRegRdsSystem: case kRegFmCtrl: case kRegRdsCtrl1: case kRegAudioPause: case kRegAudioCtrl0:
    case kRegAudioCtrl1: case kRegSearchCtrl0: case kRegSearchCtrl1: case kRegFreq0: case kRegFreq1:
    case kRegAfFreq0: case kRegAfFreq1: case kRegMask0: case kRegMask1: case kRegRdsWline:
        return true;
    default:
        return reg >= kRegBlockBMatch0 && reg <= kRegPiMask1;
    }
}

}

REGISTER_SERVICE(BroadcomBcm4329Fm);

bool BroadcomBcm4329Fm::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Bluetooth);
}

void BroadcomBcm4329Fm::Reset() {
    std::lock_guard<std::mutex> lk(mu_);
    core_.fill(0u);
    flags_ = 0u;
    for (auto& r : wide_) r.fill(0u);
}

bool BroadcomBcm4329Fm::Execute(uint16_t opcode, const uint8_t* params, size_t n, std::vector<uint8_t>& ret,
                                bool& interrupt) {
    if (opcode != kOpFmI2cAccess) return false;
    if (n <= kAccessHeader) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 fm: register access with %zu parameter bytes is not modeled", n);
    }
    if (params[1] != kDirWrite && params[1] != kDirRead) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 fm: register 0x%02X access direction %u is not modeled", params[0],
                              params[1]);
    }
    if (params[1] == kDirRead && (n != kAccessHeader + 1u || params[2] == 0u || params[2] > kMaxReadBytes)) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 fm: read of %u bytes at register 0x%02X in %zu parameter bytes is "
                              "not modeled", params[2], params[0], n);
    }
    std::lock_guard<std::mutex> lk(mu_);
    ret = {kStatusSuccess, params[0], params[1]};
    if (params[1] == kDirWrite) {
        Write(params[0], params + kAccessHeader, n - kAccessHeader, interrupt);
    } else {
        Read(params[0], params[2], ret);
    }
    return true;
}

void BroadcomBcm4329Fm::Write(uint8_t reg, const uint8_t* data, size_t n, bool& interrupt) {
    if (reg < kCoreRegisters) {
        if (reg + n > kCoreRegisters) {
            emu_.Get<Fatal>().Die("broadcom bcm4329 fm: write of %zu bytes at register 0x%02X runs past the core "
                                  "registers", n, reg);
        }
        for (size_t i = 0; i < n; ++i) WriteCore(static_cast<uint8_t>(reg + i), data[i], interrupt);
        return;
    }
    const size_t wide = WideIndex(reg);
    if (n > kWideRegisterSize) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 fm: write of %zu bytes to register 0x%02X is not modeled", n, reg);
    }
    wide_[wide].fill(0u);
    std::copy_n(data, n, wide_[wide].begin());
}

void BroadcomBcm4329Fm::Read(uint8_t reg, size_t n, std::vector<uint8_t>& ret) {
    if (reg < kCoreRegisters && reg + n <= kCoreRegisters) {
        for (size_t i = 0; i < n; ++i) ret.push_back(ReadCore(static_cast<uint8_t>(reg + i)));
        return;
    }
    if (reg == kRegRdsData) {
        ret.push_back(kRdsMarkEndByte0);
        ret.insert(ret.end(), n - 1u, kRdsMarkEndByteN);
        return;
    }
    if (reg == kRegPresetStation) {
        ret.insert(ret.end(), n, kNoSignal);
        return;
    }
    if ((reg == kRegPcmRoute && n == 1u) || (reg == kRegVolume && n == kVolumeBytes)) {
        const auto& value = wide_[WideIndex(reg)];
        ret.insert(ret.end(), value.begin(), value.begin() + n);
        return;
    }
    emu_.Get<Fatal>().Die("broadcom bcm4329 fm: read of %zu bytes at register 0x%02X is not modeled", n, reg);
}

void BroadcomBcm4329Fm::WriteCore(uint8_t reg, uint8_t value, bool& interrupt) {
    if (reg == kRegMask0 && (value & ~kMask0Modeled) != 0u) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 fm: interrupt mask 0 value 0x%02X is not modeled", value);
    }
    if (reg == kRegMask1 && (value & ~kMask1Modeled) != 0u) {
        emu_.Get<Fatal>().Die("broadcom bcm4329 fm: interrupt mask 1 value 0x%02X is not modeled", value);
    }
    if (StoredRegister(reg) || reg == kRegRdsCtrl0) {
        core_[reg] = value;
        if (reg == kRegMask0 || reg == kRegMask1) Raise(0u, interrupt);
        return;
    }
    if (reg == kRegSearchTune && (value == kSearchInactive || value == kSearchPreset || value == kSearchAuto)) {
        core_[reg] = value;
        if (value == kSearchPreset) Raise(kFlagTuneFinished, interrupt);
        if (value == kSearchAuto) Raise(SearchOutcome(), interrupt);
        return;
    }
    emu_.Get<Fatal>().Die("broadcom bcm4329 fm: write of 0x%02X to register 0x%02X is not modeled", value, reg);
}

uint8_t BroadcomBcm4329Fm::ReadCore(uint8_t reg) {
    if (StoredRegister(reg)) return core_[reg];
    if (reg == kRegCarrier || reg == kRegRssi) return kNoSignal;
    if (reg == kRegFlag0 || reg == kRegFlag1) {
        const unsigned shift = reg == kRegFlag0 ? 0u : 8u;
        const uint8_t  value = static_cast<uint8_t>(flags_ >> shift);
        flags_ = static_cast<uint16_t>(flags_ & ~(0xFFu << shift));
        return value;
    }
    emu_.Get<Fatal>().Die("broadcom bcm4329 fm: read of register 0x%02X is not modeled", reg);
}

uint16_t BroadcomBcm4329Fm::SearchOutcome() {
    const uint8_t method = wide_[WideIndex(kRegSearchMethod)][0];
    if (method == kMethodSeek) return kFlagTuneFail;
    if (method == kMethodScanAll || method == kMethodNoiseEstimate) return kFlagTuneFinished;
    emu_.Get<Fatal>().Die("broadcom bcm4329 fm: search method %u is not modeled", method);
}

size_t BroadcomBcm4329Fm::WideIndex(uint8_t reg) const {
    for (size_t i = 0; i < kWideRegisters; ++i) {
        if (kWideRegs[i] == reg) return i;
    }
    emu_.Get<Fatal>().Die("broadcom bcm4329 fm: register 0x%02X is not modeled", reg);
}

void BroadcomBcm4329Fm::Raise(uint16_t flags, bool& interrupt) {
    flags_ |= flags;
    const uint16_t mask = static_cast<uint16_t>(core_[kRegMask0] | (core_[kRegMask1] << 8));
    if ((flags_ & mask) != 0u) interrupt = true;
}

void BroadcomBcm4329Fm::SaveState(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mu_);
    w.WriteBytes("bcm4329_fm_core_registers", core_.data(), core_.size());
    w.Write<uint16_t>("bcm4329_fm_flags", flags_);
    w.WriteBytes("bcm4329_fm_wide_registers", wide_.data()->data(), kWideRegisters * kWideRegisterSize);
}

void BroadcomBcm4329Fm::RestoreState(StateReader& r) {
    std::lock_guard<std::mutex> lk(mu_);
    r.ReadBytes("bcm4329_fm_core_registers", core_.data(), core_.size());
    r.Read("bcm4329_fm_flags", flags_);
    r.ReadBytes("bcm4329_fm_wide_registers", wide_.data()->data(), kWideRegisters * kWideRegisterSize);
}

}
