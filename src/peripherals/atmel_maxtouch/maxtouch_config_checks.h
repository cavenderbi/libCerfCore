#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <span>

namespace cerfcore {

class MaxTouchController;

class MaxTouchConfigChecks : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void RequireCoreModeled(const MaxTouchController& chip) const;
    bool GeometryFits(const MaxTouchController& chip, std::span<const uint8_t> config, uint16_t nvm_start,
                      uint8_t mode) const;
};

}
