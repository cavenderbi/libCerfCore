#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class Msm8255SmdPacketConsumer {
public:
    virtual uint32_t AnswerPacket(uint32_t in_pa, uint32_t len, uint32_t out_pa,
                                  uint32_t out_cap) = 0;

protected:
    ~Msm8255SmdPacketConsumer() = default;
};

class Msm8255SmdPacketChannel : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    uint32_t Answer(Msm8255SmdPacketConsumer& consumer, uint32_t in_pa, uint32_t in_avail,
                    uint32_t ring_bytes, uint32_t out_pa, uint32_t out_cap, uint32_t& consumed);
};

}
