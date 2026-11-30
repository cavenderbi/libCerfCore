#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <span>

namespace cerfcore {

class MaxTouchFactoryNvm : public Service {
public:
    using Service::Service;

    virtual std::span<const uint8_t> Bytes() const = 0;
};

}
