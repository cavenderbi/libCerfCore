#include "../../socs/vr4121/vr4121_bcu_board.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include "../../core/board_config.h"
#include "../ram_param_id.h"
#include "casio_jx530_family_id.h"

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kBankBytes = 16u << 20;

class CasioJx530Vr4121BcuBoard : public Vr4121BcuBoard {
public:
    using Vr4121BcuBoard::Vr4121BcuBoard;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::CasioJx530;
    }

    bool Sdram() const override { return false; }

    std::optional<Vr4121DramWiring> DramWiring() const override {
        const uint32_t   bytes = emu_.Get<BoardConfig>().SelectedBytes(BoardConfigParamId::Ram);
        Vr4121DramWiring wiring;
        wiring.dbus32 = true;
        for (uint32_t bank = 0; bank < bytes / kBankBytes; ++bank) wiring.bank_chip_bytes[bank] = kBankBytes;
        return wiring;
    }

    std::vector<Vr41xxBcuBootWrite> KernelEntryWrites() const override {
        return {
            { 0x00u, 0xE050u },
            { 0x04u, 0x3333u },
            { 0x0Au, 0x2754u },
        };
    }

    std::optional<Vr4121Revision> Revision() const override { return std::nullopt; }
};

}

REGISTER_SERVICE_AS(CasioJx530Vr4121BcuBoard, Vr4121BcuBoard);

}
