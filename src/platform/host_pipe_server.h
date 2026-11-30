#pragma once

#include "host_stream.h"

#include <memory>
#include <string>

namespace cerfcore {

namespace host_platform {

bool                              PipeServersAvailable();
std::string                       DefaultPipeName(const std::string& stem);
std::unique_ptr<HostStreamSource> NewPipeServer(const std::string& name);

}

}
