#pragma once

#include "plane_fetch.h"

#include <cerfcore/core/service.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace cerfcore {

using PlaneMemoryWrite = std::function<void(uint32_t address, const uint8_t* src, uint32_t bytes)>;

class PlanePack : public Service {
public:
    using Service::Service;

    void Pack(const PlaneSource& dst, bool chroma_offsite, const std::vector<PlaneSample>& in,
              const PlaneMemoryWrite& write);

private:
    std::vector<uint8_t> row_;
};

}
