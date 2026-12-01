#pragma once

#include <cerfcore/peripherals/peripheral_base.h>

#include <cstdint>

namespace cerfcore {

inline constexpr uint32_t kMsm8255GptHz = 32768u;

class Msm8255GptCounter : public Peripheral {
public:
    using Peripheral::Peripheral;

    virtual uint32_t GptCount() = 0;
};

}
