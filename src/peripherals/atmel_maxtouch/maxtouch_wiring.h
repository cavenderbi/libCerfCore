#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class MaxTouchWiring : public Service {
public:
    using Service::Service;

    virtual uint8_t DeviceAddress() const        = 0;
    virtual bool    XLinesFollowSurfaceY() const = 0;
};

}
