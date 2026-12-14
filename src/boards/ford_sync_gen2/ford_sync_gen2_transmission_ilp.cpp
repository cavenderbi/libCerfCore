#include "ford_sync_gen2_transmission.h"
#include "ford_sync_gen2_family_id.h"
#include "ford_sync_gen2_ilp_channel.h"
#include "ford_sync_gen2_ilp_signals.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>

#include <cstdint>

namespace cerfcore {

namespace {

/* EA5T-14D544-BA.sec, VNIGeneralSvc.dll CPRNDL (0xC1588694): SigID 0x02000048,
   4 bits (0=Park, 1=Reverse, 2=Neutral, 3=Drive). */
constexpr uint32_t kPrndlSigId = 0x02000048u;

class FordSyncGen2TransmissionIlp : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override {
        auto* board = emu_.TryGet<BoardContext>();
        return board && board->GetBoardFamilyId() == BoardFamilyId::FordSyncGen2;
    }

    void OnReady() override {
        emu_.Get<FordSyncGen2IlpChannel>().RegisterDevice({
            "transmission",
            [this](bool force) { Refresh(force); },
            {},
            {},
            {},
            [this](StateWriter& w) { emu_.Get<FordSyncGen2Transmission>().SaveState(w); },
            [this](StateReader& r) { emu_.Get<FordSyncGen2Transmission>().RestoreState(r); },
            [this] { emu_.Get<FordSyncGen2Transmission>().Reset(); }
        });
        Refresh(true);
    }

private:
    uint64_t revision_ = UINT64_MAX;

    void Refresh(bool force) {
        auto&      signals = emu_.Get<FordSyncGen2IlpSignals>();
        const auto tx      = emu_.Get<FordSyncGen2Transmission>().Read();
        if (force || tx.revision != revision_) {
            if (tx.available)
                signals.SetReportedValue(kPrndlSigId, static_cast<uint64_t>(tx.gear));
            else
                signals.ClearReportedValue(kPrndlSigId);
            revision_ = tx.revision;
        }
    }
};

REGISTER_SERVICE(FordSyncGen2TransmissionIlp);

}

}
