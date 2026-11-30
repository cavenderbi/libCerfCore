#pragma once

#include "host_stream.h"

#include <memory>

namespace cerfcore {

namespace host_platform {

bool                              PseudoTerminalsAvailable();
std::unique_ptr<HostStreamSource> NewPseudoTerminal();

}

}
