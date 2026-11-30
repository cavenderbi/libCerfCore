#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class NationalSemiconductorLm3555Wiring : public Service {
public:
    using Service::Service;

    virtual bool     TorchHigh() const        = 0;
    virtual bool     StrobeHigh() const       = 0;
    virtual uint32_t SeriesLeds() const       = 0;
    virtual bool     LightIndicator(bool lit) = 0;
};

}
