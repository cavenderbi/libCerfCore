#include "broadcom_bcm4329_backplane.h"

#include "broadcom_bcm4329_chip_common.h"
#include "broadcom_bcm4329_dongle.h"
#include "broadcom_bcm4329_sdio_device.h"
#include "broadcom_bcm4329_socram.h"
#include "broadcom_bcm4329_wifi_part_id.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint32_t kCoreWindow     = 0x1000u;
constexpr uint32_t kAgentBase      = 0xF00u;
constexpr uint32_t kSbAdMatch1     = 0xF70u;
constexpr uint32_t kSbImState      = 0xF90u;
constexpr uint32_t kSbTmStateLow   = 0xF98u;
constexpr uint32_t kSbTmStateHigh  = 0xF9Cu;
constexpr uint32_t kSbIdLow        = 0xFF8u;
constexpr uint32_t kSbIdHigh       = 0xFFCu;

constexpr uint32_t kTmlReset       = 0x00000001u;
constexpr uint32_t kTmlReject      = 0x00000002u;
constexpr uint32_t kTmlClockEnable = 0x00010000u;
constexpr uint32_t kTmlForceGated  = 0x00020000u;
constexpr uint32_t kTmlModelled    = kTmlReset | kTmlReject | kTmlClockEnable | kTmlForceGated;

constexpr uint32_t kImReject       = 0x02000000u;

constexpr uint32_t kIdlInitiator   = 0x00000080u;
constexpr uint32_t kIdlSonics23    = 0x10000000u;
constexpr uint32_t kVendorBroadcom = 0x4243u;
constexpr uint32_t kCoreCodeMask   = 0x8FFu;
constexpr uint32_t kTmhNextBusCoresShift = 16u;

constexpr uint16_t kCoreChipCommon = 0x800u;
constexpr uint16_t kCoreSocram     = 0x80Eu;
constexpr uint16_t kCore80211      = 0x812u;
constexpr uint16_t kCoreSdioDevice = 0x829u;
constexpr uint16_t kCoreArmCm3     = 0x82Au;
constexpr uint16_t kCoreOcpBridge  = 0x830u;
constexpr uint16_t kCoreAhbBridge  = 0x832u;

constexpr uint8_t kChipCommonRev = 20u;
constexpr uint8_t kSocramRev     = 1u;
constexpr uint8_t kRevStub       = 0u;

constexpr uint32_t kWlBus   = 0x18000000u;
constexpr uint32_t kSdioBus = 0x18010000u;

struct SbCore {
    uint32_t base;
    uint16_t code;
    uint8_t  rev;
    bool     initiator;
    uint32_t next_bus;
    uint32_t next_bus_cores;
};

constexpr std::array<SbCore, BroadcomBcm4329Backplane::kCoreCount> kCores = {{
    {kWlBus + 0x0000u, kCoreChipCommon, kChipCommonRev, false, 0u, 0u},
    {kWlBus + 0x1000u, kCore80211, kRevStub, true, 0u, 0u},
    {kWlBus + 0x2000u, kCoreArmCm3, kRevStub, true, 0u, 0u},
    {kWlBus + 0x3000u, kCoreSocram, kSocramRev, false, 0u, 0u},
    {kWlBus + 0x4000u, kCoreOcpBridge, kRevStub, true, kSdioBus, 4u},
    {kSdioBus + 0x0000u, kCoreOcpBridge, kRevStub, true, kWlBus, 5u},
    {kSdioBus + 0x1000u, kCoreSdioDevice, kRevStub, true, 0u, 0u},
    {kSdioBus + 0x2000u, kCoreAhbBridge, kRevStub, true, 0u, 0u},
    {kSdioBus + 0x3000u, kCoreSocram, kRevStub, false, 0u, 0u},
}};

constexpr uint32_t kChipCommonCore = 0u;
constexpr uint32_t kArmCore        = 2u;
constexpr uint32_t kSocramCore     = 3u;
constexpr uint32_t kSdioDeviceCore = 6u;

constexpr uint32_t IdHigh(const SbCore& core) {
    return (kVendorBroadcom << 16) | ((core.code & kCoreCodeMask) << 4) |
           ((core.rev & 0x70u) << 8) | (core.rev & 0x0Fu);
}

}

bool BroadcomBcm4329Backplane::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329Backplane::OnReady() {
    PowerOnReset();
}

void BroadcomBcm4329Backplane::PowerOnReset() {
    state_low_.fill(kTmlClockEnable);
    initiator_state_.fill(0u);
    emu_.Get<BroadcomBcm4329ChipCommon>().PowerOnReset();
    emu_.Get<BroadcomBcm4329SdioDevice>().PowerOnReset();
    emu_.Get<BroadcomBcm4329Dongle>().Stop();
}

uint32_t BroadcomBcm4329Backplane::CoreIndex(uint32_t addr) const {
    for (uint32_t i = 0; i < kCoreCount; ++i) {
        if (addr - kCores[i].base < kCoreWindow) return i;
    }
    Unmodeled("access outside every core", addr, 0u);
}

void BroadcomBcm4329Backplane::ReadMemoryBytes(uint32_t addr, uint8_t* out, uint32_t bytes) {
    RequireMemoryRange(addr, bytes);
    const std::vector<uint8_t> data = emu_.Get<BroadcomBcm4329Socram>().ReadMemory(addr, bytes);
    std::copy(data.begin(), data.end(), out);
}

void BroadcomBcm4329Backplane::WriteMemoryBytes(uint32_t addr, const uint8_t* data, uint32_t bytes) {
    RequireMemoryRange(addr, bytes);
    emu_.Get<BroadcomBcm4329Socram>().WriteMemory(addr, data, bytes);
}

void BroadcomBcm4329Backplane::RequireMemoryRange(uint32_t addr, uint32_t bytes) {
    if (addr >= BroadcomBcm4329Socram::kMemorySize || bytes > BroadcomBcm4329Socram::kMemorySize - addr) {
        Unmodeled("byte access outside SOCRAM memory, bytes", addr, bytes);
    }
    RequireRunning(kSocramCore, addr);
}

uint32_t BroadcomBcm4329Backplane::Read32(uint32_t addr) {
    if (addr < BroadcomBcm4329Socram::kMemorySize) {
        RequireRunning(kSocramCore, addr);
        return emu_.Get<BroadcomBcm4329Socram>().ReadMemory32(addr);
    }
    const uint32_t core   = CoreIndex(addr);
    const uint32_t offset = addr - kCores[core].base;
    if (offset >= kAgentBase) return ReadAgent(core, offset);
    RequireRunning(core, addr);
    switch (core) {
    case kChipCommonCore: return emu_.Get<BroadcomBcm4329ChipCommon>().Read(offset);
    case kSocramCore:     return emu_.Get<BroadcomBcm4329Socram>().Read(offset);
    case kSdioDeviceCore: return emu_.Get<BroadcomBcm4329SdioDevice>().Read(offset);
    default:              break;
    }
    Unmodeled("core register read", addr, 0u);
}

void BroadcomBcm4329Backplane::Write32(uint32_t addr, uint32_t value) {
    if (addr < BroadcomBcm4329Socram::kMemorySize) {
        RequireRunning(kSocramCore, addr);
        emu_.Get<BroadcomBcm4329Socram>().WriteMemory32(addr, value);
        return;
    }
    const uint32_t core   = CoreIndex(addr);
    const uint32_t offset = addr - kCores[core].base;
    if (offset >= kAgentBase) {
        WriteAgent(core, offset, value);
        return;
    }
    RequireRunning(core, addr);
    switch (core) {
    case kChipCommonCore:
        emu_.Get<BroadcomBcm4329ChipCommon>().Write(offset, value);
        return;
    case kSocramCore:
        emu_.Get<BroadcomBcm4329Socram>().Write(offset, value);
        return;
    case kSdioDeviceCore:
        emu_.Get<BroadcomBcm4329SdioDevice>().Write(offset, value);
        return;
    default:
        break;
    }
    Unmodeled("core register write", addr, value);
}

void BroadcomBcm4329Backplane::RequireRunning(uint32_t core, uint32_t addr) const {
    if ((state_low_[core] & (kTmlReset | kTmlClockEnable)) != kTmlClockEnable) {
        Unmodeled("core register access while the core is held in reset or unclocked", addr,
                  state_low_[core]);
    }
}

uint32_t BroadcomBcm4329Backplane::ReadAgent(uint32_t core, uint32_t offset) const {
    const SbCore& c = kCores[core];
    switch (offset) {
    case kSbIdHigh:      return IdHigh(c);
    case kSbIdLow:       return kIdlSonics23 | (c.initiator ? kIdlInitiator : 0u);
    case kSbTmStateLow:  return state_low_[core];
    case kSbTmStateHigh: return c.next_bus_cores << kTmhNextBusCoresShift;
    case kSbImState:     return initiator_state_[core];
    case kSbAdMatch1:
        if (c.next_bus != 0u) return c.next_bus;
        break;
    default:
        break;
    }
    Unmodeled("agent register read", c.base + offset, 0u);
}

void BroadcomBcm4329Backplane::WriteAgent(uint32_t core, uint32_t offset, uint32_t value) {
    const SbCore& c = kCores[core];
    if (offset == kSbTmStateLow && (value & ~kTmlModelled) == 0u) {
        WriteStateLow(core, value);
        return;
    }
    if (offset == kSbImState && c.initiator && (value & ~kImReject) == 0u) {
        initiator_state_[core] = value;
        return;
    }
    Unmodeled("agent register write", c.base + offset, value);
}

void BroadcomBcm4329Backplane::WriteStateLow(uint32_t core, uint32_t value) {
    const bool was_running = (state_low_[core] & (kTmlReset | kTmlClockEnable)) == kTmlClockEnable;
    const bool running     = (value & (kTmlReset | kTmlClockEnable)) == kTmlClockEnable;
    if (core == kArmCore && running != was_running) {
        auto& dongle = emu_.Get<BroadcomBcm4329Dongle>();
        if (running) {
            dongle.Start();
        } else {
            dongle.Stop();
        }
    }
    if (running != was_running) {
        LOG(Periph, "broadcom bcm4329 backplane: core 0x%03X at 0x%08X %s\n", kCores[core].code,
            kCores[core].base, running ? "runs" : "is held");
    }
    state_low_[core] = value;
}

void BroadcomBcm4329Backplane::SaveState(StateWriter& w) {
    for (uint32_t v : state_low_) w.Write<uint32_t>("bcm4329_sb_tmstatelow", v);
    for (uint32_t v : initiator_state_) w.Write<uint32_t>("bcm4329_sb_imstate", v);
    emu_.Get<BroadcomBcm4329ChipCommon>().SaveState(w);
    emu_.Get<BroadcomBcm4329SdioDevice>().SaveState(w);
    emu_.Get<BroadcomBcm4329Socram>().SaveState(w);
    emu_.Get<BroadcomBcm4329Dongle>().SaveState(w);
}

void BroadcomBcm4329Backplane::RestoreState(StateReader& r) {
    for (uint32_t& v : state_low_) r.Read("bcm4329_sb_tmstatelow", v);
    for (uint32_t& v : initiator_state_) r.Read("bcm4329_sb_imstate", v);
    emu_.Get<BroadcomBcm4329ChipCommon>().RestoreState(r);
    emu_.Get<BroadcomBcm4329SdioDevice>().RestoreState(r);
    emu_.Get<BroadcomBcm4329Socram>().RestoreState(r);
    emu_.Get<BroadcomBcm4329Dongle>().RestoreState(r);
}

void BroadcomBcm4329Backplane::Unmodeled(const char* what, uint32_t addr, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 backplane: %s at 0x%08X (value 0x%08X) is not modeled",
                          what, addr, value);
}

REGISTER_SERVICE(BroadcomBcm4329Backplane);

}
