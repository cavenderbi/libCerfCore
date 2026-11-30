#include <cerfcore/peripherals/peripheral_base.h>

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/board_database.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include "../../core/board_parts.h"
#include "../../core/ram_generic_part_id.h"
#include "../../peripherals/floating_bus.h"
#include "../../peripherals/peripheral_dispatcher.h"
#include "pr31500_id.h"
#include "pr31700_id.h"
#include "pr31x00_biu.h"
#include "pr31x00_dram_banks.h"
#include "pr31x00_reset_line.h"

#include <cstdint>
#include <string_view>

namespace cerfcore {

namespace {

constexpr uint32_t kLanes         = 4u;
constexpr uint32_t kHalfCycleLane = 2u;

constexpr char kTag[] = "PR31x00 DRAM bank 0 undriven lane";

class Pr31x00DramBank0Lanes : public Peripheral {
public:
    using Peripheral::Peripheral;

    bool ShouldRegister() override {
        const std::string_view soc = emu_.Get<BoardContext>().GetSocId();
        if (soc != SocId::Pr31500 && soc != SocId::Pr31700) return false;
        const DbPart* ram = emu_.Get<BoardParts>().Find(GenericPartId::Ram);
        return ram && ram->data_bits;
    }

    void OnReady() override {
        const uint32_t data_bits = *emu_.Get<BoardParts>().Find(GenericPartId::Ram)->data_bits;
        if (data_bits == 32u) {
            part_conf_ = Pr31x00Biu::kBank0Dram32;
        } else if (data_bits == 16u) {
            part_conf_ = Pr31x00Biu::kBank0Dram16;
        } else {
            emu_.Get<Fatal>().Die("Pr31x00DramBank0Lanes: bank 0 runs no %u-bit DRAM cycles", data_bits);
        }
        part_bytes_ = data_bits / 8u;
        part_lane0_ = kLanes - part_bytes_;
        memory_     = &emu_.Get<EmulatedMemory>();
        biu_        = &emu_.Get<Pr31x00Biu>();
        emu_.Get<PeripheralDispatcher>().Register(this);
        biu_->RegisterConfig0Listener([this] { ApplyBank0Conf(); });
        emu_.Get<Pr31x00ResetLine>().RegisterReleaseListener([this] {
            if (emu_.Get<GuestCpuReset>().DeliveredResetReportedWarm()) biu_->PresetBank0Conf(part_conf_);
        });
        ApplyBank0Conf();
    }

    uint32_t MmioBase() const override { return kPr31x00DramBank0Base; }
    uint32_t MmioSize() const override { return kPr31x00DramBankBytes; }

    uint8_t  ReadByte(uint32_t addr) override { return static_cast<uint8_t>(Read(addr, 1u)); }
    uint16_t ReadHalf(uint32_t addr) override { return static_cast<uint16_t>(Read(addr, 2u)); }
    uint32_t ReadWord(uint32_t addr) override { return Read(addr, 4u); }

    void WriteByte(uint32_t addr, uint8_t value) override { Write(addr, 1u, value); }
    void WriteHalf(uint32_t addr, uint16_t value) override { Write(addr, 2u, value); }
    void WriteWord(uint32_t addr, uint32_t value) override { Write(addr, 4u, value); }

private:
    struct Byte {
        uint32_t cycle;
        uint32_t lane;
    };

    uint32_t Read(uint32_t addr, uint32_t bytes) {
        uint32_t value = 0u;
        for (uint32_t i = 0; i < bytes; ++i) {
            const Byte     b    = ByteAt(addr + i);
            const uint32_t byte = PartDrives(b) ? *Cell(b, false) : bus_.Read8(kTag, addr + i);
            value |= byte << (8u * i);
        }
        return value;
    }

    void Write(uint32_t addr, uint32_t bytes, uint32_t value) {
        for (uint32_t i = 0; i < bytes; ++i) {
            const Byte b = ByteAt(addr + i);
            if (PartDrives(b)) {
                *Cell(b, true) = static_cast<uint8_t>(value >> (8u * i));
            } else {
                bus_.Write(kTag, 8u, addr + i);
            }
        }
    }

    Byte ByteAt(uint32_t addr) const {
        const uint32_t offset = addr - kPr31x00DramBank0Base;
        if (cycle_conf_ == Pr31x00Biu::kBank0Dram32) return {offset >> 2, offset & (kLanes - 1u)};
        return {offset >> 1, kHalfCycleLane + (offset & 1u)};
    }

    bool PartDrives(const Byte& b) const { return b.lane >= part_lane0_; }

    uint8_t* Cell(const Byte& b, bool write) {
        const uint32_t stored = (b.cycle * part_bytes_ + b.lane - part_lane0_) & (kPr31x00DramBankBytes - 1u);
        return memory_->TranslateBacking(kPr31x00DramBank0Base + stored, 1u, write);
    }

    void ApplyBank0Conf() {
        const uint32_t conf = biu_->Bank0Conf();
        if (conf != Pr31x00Biu::kBank0Dram16 && conf != Pr31x00Biu::kBank0Dram32) {
            emu_.Get<Fatal>().Die("Pr31x00DramBank0Lanes: BANK0CONF %u selects SDRAM cycles on a DRAM bank 0",
                                  conf);
        }
        const bool changed = conf != cycle_conf_;
        cycle_conf_ = conf;
        memory_->SetBusAccess(kPr31x00DramBank0Base, conf == part_conf_);
        if (changed) {
            LOG(Mem, "PR31x00 DRAM bank 0: %u-bit cycles on a %u-bit part\n",
                conf == Pr31x00Biu::kBank0Dram32 ? 32u : 16u, part_bytes_ * 8u);
        }
    }

    EmulatedMemory* memory_     = nullptr;
    Pr31x00Biu*     biu_        = nullptr;
    FloatingBus     bus_;
    uint32_t        part_conf_  = 0u;
    uint32_t        part_bytes_ = 0u;
    uint32_t        part_lane0_ = 0u;
    uint32_t        cycle_conf_ = Pr31x00Biu::kBank0Dram16;
};

}

REGISTER_SERVICE(Pr31x00DramBank0Lanes);

}
