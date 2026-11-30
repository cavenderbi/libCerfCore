#pragma once

#include <cstdint>
#include <string>

namespace cerfcore {

struct HostSideFailure {
    std::string reason;
    uint32_t    code = 0;
    std::string subject;
};

}
