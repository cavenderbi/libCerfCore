#pragma once

#include <cerfcore/core/service.h>

namespace cerfcore {

class TiDrv8601Wiring : public Service {
public:
    using Service::Service;

    virtual bool EnableHigh() const  = 0;
    virtual bool InputDriven() const = 0;
};

}
