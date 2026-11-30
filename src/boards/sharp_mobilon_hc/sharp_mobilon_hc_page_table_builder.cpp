#include "../unmapped_window_page_table_builder.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/boards/board_context.h>
#include "../../socs/pr31x00/pr31x00_dram_banks.h"
#include "sharp_mobilon_hc_family_id.h"
#include "sharp_mobilon_hc_memory.h"

#include <cstdint>
#include <vector>

namespace cerfcore {

namespace {

/* TX39 BIU CONFIG_REG 0x10C00000, len 0x00200000; kseg1 VA 0xB0C00000. */
constexpr uint32_t kRegsVaBase = 0xB0C00000u;
constexpr uint32_t kRegsPaBase = 0x10C00000u;
constexpr uint32_t kRegsSize   = 0x00200000u;

class SharpMobilonHcPageTableBuilder : public UnmappedWindowPageTableBuilder {
public:
    using UnmappedWindowPageTableBuilder::UnmappedWindowPageTableBuilder;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::SharpMobilonHc;
    }

    void OnReady() override {
        const auto& memory = emu_.Get<SharpMobilonHcMemory>();
        bank0_ = CachedWindowDram(kPr31x00DramBank0Base, memory.Bank0Bytes(), kPr31x00DramBankBytes,
                                  kPr31x00DramBankBytes);
        bank1_ = CachedWindowDram(kPr31x00DramBank1Base, memory.Bank1Bytes(), kPr31x00DramBankBytes,
                                  kPr31x00DramBankBytes);
        rom_   = PlaceEntryXipRom(bank0_.region.va_base, bank0_.region.size);
    }

    std::vector<DramRegion> CachedDramRegions() const override {
        std::vector<DramRegion> regions;
        bank0_.AddCachedTo(regions);
        bank1_.AddCachedTo(regions);
        return regions;
    }

    std::vector<BackedRegion> BackedMemoryRegions() const override {
        std::vector<BackedRegion> regions;
        bank0_.AddBackedTo(regions);
        bank1_.AddBackedTo(regions);
        regions.push_back({ rom_.va_base, rom_.pa_base, rom_.size, MemoryKind::kRom });
        return regions;
    }

    std::vector<DramRegion> MappedVaSpans() const override {
        std::vector<DramRegion> spans;
        bank0_.AddMappedTo(spans);
        bank1_.AddMappedTo(spans);
        spans.push_back(rom_);
        spans.push_back({ kRegsVaBase, kRegsPaBase, kRegsSize });
        return spans;
    }

private:
    UnmappedWindowDram bank0_{};
    UnmappedWindowDram bank1_{};
    DramRegion         rom_{};
};

}  /* namespace */

REGISTER_SERVICE_AS(SharpMobilonHcPageTableBuilder, PageTableBuilder);

}
