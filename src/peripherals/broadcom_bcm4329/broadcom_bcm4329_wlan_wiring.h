#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class BroadcomBcm4329WlanWiring : public Service {
public:
    using Service::Service;

    virtual uint32_t SlotIndex() const = 0;
};

}
