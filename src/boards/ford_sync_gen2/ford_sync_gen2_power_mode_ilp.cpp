#include "ford_sync_gen2_family_id.h"
#include "ford_sync_gen2_ilp_channel.h"
#include "ford_sync_gen2_ilp_signals.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>

namespace cerfcore {

namespace {

/* EA5T-14D544-BA.sec, VNIGeneralSvc.dll CPowerModeListener (0xC158F874):
   0x02000001 == 1 and 0x02000002 == 3 gate publishing 0x02000003 as
   EVM_VEHPOWER_POWERMODE (23000). SMService.dll FUN_42c6214c requires
   VehiclePower.PowerMode in {6, 7, 9} to enable Rear-View Camera. */
class FordSyncGen2PowerModeIlp : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override {
        auto* board = emu_.TryGet<BoardContext>();
        return board && board->GetBoardFamilyId() == BoardFamilyId::FordSyncGen2;
    }

    void OnReady() override {
        auto& signals = emu_.Get<FordSyncGen2IlpSignals>();
        signals.RegisterComposite({0x02000001u, 0x02000002u, 0x02000003u});
        emu_.Get<FordSyncGen2IlpChannel>().RegisterDevice({
            "power-mode",
            [this](bool force) {
                if (force) Refresh();
            },
            {},
            {},
            {},
            [](StateWriter&) {},
            [](StateReader&) {},
            [] {}
        });
        Refresh();
    }

private:
    void Refresh() {
        auto& signals = emu_.Get<FordSyncGen2IlpSignals>();
        signals.SetReportedValue(0x02000000u, 0u);  /* CarMode: 0=Normal (3=Transport) */
        signals.SetReportedValue(0x02000001u, 1u);
        signals.SetReportedValue(0x02000002u, 3u);
        signals.SetReportedValue(0x02000003u, 6u);
    }
};

REGISTER_SERVICE(FordSyncGen2PowerModeIlp);

}

}
