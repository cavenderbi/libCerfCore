#include "ford_sync_gen2_transmission.h"

#include <cerfcore/boards/board_context.h>
#include "ford_sync_gen2_family_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

REGISTER_SERVICE(FordSyncGen2Transmission);

bool FordSyncGen2Transmission::ShouldRegister() {
    auto* board = emu_.TryGet<BoardContext>();
    return board && board->GetBoardFamilyId() == BoardFamilyId::FordSyncGen2;
}

FordSyncGen2Transmission::Snapshot FordSyncGen2Transmission::Read() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

void FordSyncGen2Transmission::Set(GearPosition gear) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_.available = true;
    state_.gear      = gear;
    ++state_.revision;
    LOG(Board, "[TX] Set gear=%u rev=%llu\n", static_cast<unsigned>(gear),
        static_cast<unsigned long long>(state_.revision));
}

void FordSyncGen2Transmission::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    state_.available = false;
    ++state_.revision;
}

void FordSyncGen2Transmission::Reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    state_.available = true;
    state_.gear      = GearPosition::kPark;
    ++state_.revision;
}

TransmissionState FordSyncGen2Transmission::State() const {
    const Snapshot s = Read();
    return TransmissionState{s.available, s.gear};
}

void FordSyncGen2Transmission::SetState(const TransmissionState& s) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.available = s.reported;
        state_.gear      = s.gear;
        ++state_.revision;
        LOG(Board, "[TX] SetState reported=%u gear=%u rev=%llu\n", s.reported ? 1u : 0u,
            static_cast<unsigned>(s.gear), static_cast<unsigned long long>(state_.revision));
    }
    Changed();
}

void FordSyncGen2Transmission::SaveState(StateWriter& w) const {
    std::lock_guard<std::mutex> lock(mutex_);
    w.Write<uint8_t>("available", state_.available ? 1u : 0u);
    w.Write<uint8_t>("gear", static_cast<uint8_t>(state_.gear));
}

void FordSyncGen2Transmission::RestoreState(StateReader& r) {
    std::lock_guard<std::mutex> lock(mutex_);
    uint8_t available = 1;
    uint8_t gear      = 0;
    r.Read("available", available);
    r.Read("gear", gear);
    state_.available = available != 0;
    state_.gear      = gear <= static_cast<uint8_t>(GearPosition::kDrive)
                           ? static_cast<GearPosition>(gear)
                           : GearPosition::kPark;
    ++state_.revision;
}

}
