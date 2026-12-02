#pragma once

#include "../socket_replug_gap.h"

#include <cerfcore/host/machine_socket.h>

#include <functional>
#include <memory>
#include <mutex>
#include <optional>

namespace cerfcore {

class CerfEmulator;
class PcmciaCard;
class StateReader;
class StateWriter;

class PcmciaSwapGap {
public:
    using Seat = std::function<void(std::unique_ptr<PcmciaCard>)>;

    PcmciaSwapGap(CerfEmulator& emu, Seat seat);
    ~PcmciaSwapGap();

    void                        Open();
    bool                        Hold(std::unique_ptr<PcmciaCard>& card, bool& replaced);
    bool                        Drop();
    std::optional<InsertedItem> HeldItem() const;

    void Save(StateWriter& w);
    void Restore(StateReader& r);
    void PostRestore();

private:
    void SeatHeld();

    CerfEmulator&               emu_;
    Seat                        seat_;
    mutable std::mutex          mtx_;
    std::unique_ptr<PcmciaCard> held_;
    SocketReplugGap             gap_;
};

}
