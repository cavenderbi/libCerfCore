#include "../dram_bank_open_bus.h"

#include <cerfcore/core/cerf_emulator.h>
#include "../../socs/pr31x00/pr31x00_dram_banks.h"
#include "philips_nino_family_id.h"

#include <cstdint>
#include <string_view>

namespace cerfcore {

namespace {

class PhilipsNinoEmptyDramBank1 : public DramBankOpenBus {
public:
    using DramBankOpenBus::DramBankOpenBus;

protected:
    uint32_t         BankPaBase() const override { return kPr31x00DramBank1Base; }
    uint32_t         BankBytes() const override { return kPr31x00DramBankBytes; }
    std::string_view WindowBoardFamilyId() const override { return BoardFamilyId::PhilipsNino; }
    const char*      WindowTag() const override { return "PhilipsNinoDramBank1"; }
};

}

REGISTER_SERVICE(PhilipsNinoEmptyDramBank1);

}
