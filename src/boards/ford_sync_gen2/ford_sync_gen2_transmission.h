#pragma once

#include <cerfcore/core/service.h>
#include <cerfcore/host/machine_transmission.h>

#include <cstdint>
#include <mutex>
#include <string>

namespace cerfcore {

class StateWriter;
class StateReader;

/* Ford SYNC 2 automatic PRNDL gear-position state, exposed to the host under
   FordSyncGen2Car and published to the guest over ILP SigID 0x02000048. */
class FordSyncGen2Transmission : public Service, public MachineTransmission {
public:
    using Service::Service;

    struct Snapshot {
        bool         available = true;
        GearPosition gear      = GearPosition::kPark;
        uint64_t     revision  = 0;
    };

    bool     ShouldRegister() override;
    Snapshot Read() const;

    std::string        ObjectId() const override { return "transmission"; }
    static constexpr char kObjectName[] = "Transmission";
    std::string        ObjectName() const override { return kObjectName; }
    TransmissionState  State() const override;
    void               SetState(const TransmissionState& s) override;

    void Set(GearPosition gear);
    void Clear();
    void Reset();
    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    mutable std::mutex mutex_;
    Snapshot           state_;
};

}
