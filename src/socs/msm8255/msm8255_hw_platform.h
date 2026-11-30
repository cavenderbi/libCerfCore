#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class Msm8255HwPlatform : public Service {
public:
    using Service::Service;

    virtual uint32_t PlatformType() const    = 0;
    virtual uint32_t PlatformVersion() const = 0;
};

}
