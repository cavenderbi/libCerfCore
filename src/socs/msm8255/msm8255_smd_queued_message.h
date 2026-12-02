#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class Msm8255SmdQueuedMessage : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    bool Complete(const char* channel, uint32_t header_bytes, uint32_t payload_bytes,
                  uint32_t in_avail, uint32_t ring_bytes) const;
};

}
