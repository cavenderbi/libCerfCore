#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class Msm8255ProcComm : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Run(uint32_t command);
};

}
