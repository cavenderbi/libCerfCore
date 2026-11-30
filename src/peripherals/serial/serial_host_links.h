#pragma once

#include "host_io_endpoint.h"

#include <cerfcore/core/service.h>
#include <cerfcore/host/machine_socket.h>
#include "../../host/host_side_failure.h"

#include <memory>
#include <string>

namespace cerfcore {

struct SerialLinkSpec;

class SerialHostLinks : public Service {
public:
    using Service::Service;

    struct Link {
        std::unique_ptr<HostIoEndpoint> endpoint;
        SerialLinkFacts                 facts;
        HostSideFailure                 failure;
    };

    Link Make(const std::string& link);

private:
    std::unique_ptr<HostIoEndpoint> NewEndpoint(const SerialLinkSpec& spec);
};

}
