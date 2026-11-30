#pragma once

#include "msm8255_smd_packet_channel.h"

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class Msm8255DiagControlPeer : public Service, public Msm8255SmdPacketConsumer {
public:
    using Service::Service;

    bool ShouldRegister() override;

    uint32_t AnswerPacket(uint32_t in_pa, uint32_t len, uint32_t out_pa,
                          uint32_t out_cap) override;
};

}
