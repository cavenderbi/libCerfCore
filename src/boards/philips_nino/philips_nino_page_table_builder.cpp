#include "../unmapped_window_dram_rom_page_table_builder.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/boards/board_context.h>
#include "../../socs/pr31x00/pr31x00_dram_banks.h"
#include "philips_nino_family_id.h"

namespace cerfcore {

namespace {

class PhilipsNinoPageTableBuilder : public UnmappedWindowDramRomPageTableBuilder {
public:
    using UnmappedWindowDramRomPageTableBuilder::UnmappedWindowDramRomPageTableBuilder;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetBoardFamilyId() == BoardFamilyId::PhilipsNino;
    }

    void OnReady() override {
        SetRamParamDram(kPr31x00DramBank0Base, kPr31x00DramBankBytes, DramRepeat::kPowerOfTwoSize);
        UnmappedWindowDramRomPageTableBuilder::OnReady();
    }
};

}

REGISTER_SERVICE_AS(PhilipsNinoPageTableBuilder, PageTableBuilder);

}
