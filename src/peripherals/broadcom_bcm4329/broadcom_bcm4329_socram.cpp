#include "broadcom_bcm4329_socram.h"

#include "broadcom_bcm4329_wifi_part_id.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint32_t kCoreInfo = 0x000u;

constexpr uint32_t kBankCount        = 9u;
constexpr uint32_t kBankCountShift   = 4u;
constexpr uint32_t kBankSize32KField = 1u;
constexpr uint32_t kCoreInfoWord     = (kBankCount << kBankCountShift) | kBankSize32KField;

}

bool BroadcomBcm4329Socram::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329Socram::OnReady() {
    memory_.assign(kMemorySize, 0u);
}

uint32_t BroadcomBcm4329Socram::Read(uint32_t offset) const {
    if (offset == kCoreInfo) return kCoreInfoWord;
    Unmodeled("read", offset, 0u);
}

void BroadcomBcm4329Socram::Write(uint32_t offset, uint32_t value) {
    Unmodeled("write", offset, value);
}

uint32_t BroadcomBcm4329Socram::ReadMemory32(uint32_t addr) const {
    return cerf::le::U32(memory_.data(), addr);
}

std::vector<uint8_t> BroadcomBcm4329Socram::ReadMemory(uint32_t addr, uint32_t bytes) const {
    return std::vector<uint8_t>(memory_.begin() + addr, memory_.begin() + addr + bytes);
}

void BroadcomBcm4329Socram::WriteMemory32(uint32_t addr, uint32_t value) {
    cerf::le::Put32(memory_.data() + addr, value);
}

void BroadcomBcm4329Socram::WriteMemory(uint32_t addr, const uint8_t* data, uint32_t bytes) {
    std::copy(data, data + bytes, memory_.begin() + addr);
}

void BroadcomBcm4329Socram::ClearMemory() {
    std::fill(memory_.begin(), memory_.end(), uint8_t{0});
}

void BroadcomBcm4329Socram::SaveState(StateWriter& w) {
    w.WriteBytes("bcm4329_socram_memory", memory_.data(), memory_.size());
}

void BroadcomBcm4329Socram::RestoreState(StateReader& r) {
    r.ReadBytes("bcm4329_socram_memory", memory_.data(), memory_.size());
}

void BroadcomBcm4329Socram::Unmodeled(const char* what, uint32_t offset, uint32_t value) const {
    emu_.Get<Fatal>().Die(
        "broadcom bcm4329 socram core: %s of offset 0x%03X (value 0x%08X) is not modeled", what,
        offset, value);
}

REGISTER_SERVICE(BroadcomBcm4329Socram);

}
