#pragma once

#include "machine_object.h"

#include <cstdint>

namespace cerfcore {

enum class GearPosition : uint8_t {
    kPark    = 0,
    kReverse = 1,
    kNeutral = 2,
    kDrive   = 3,
};

struct TransmissionState {
    bool         reported = true;
    GearPosition gear     = GearPosition::kPark;
};

/* Host-side transmission / PRNDL gear-position lever for vehicle boards. */
class MachineTransmission : public MachineObject {
public:
    MachineObjectKind ObjectKind() const override { return MachineObjectKind::kTransmission; }

    virtual TransmissionState State() const                        = 0;
    virtual void              SetState(const TransmissionState& s) = 0;
};

}
