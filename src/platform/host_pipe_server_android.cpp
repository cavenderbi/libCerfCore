#include "host_pipe_server.h"

namespace cerfcore {

namespace host_platform {

bool PipeServersAvailable() { return false; }

std::string DefaultPipeName(const std::string&) { return {}; }

std::unique_ptr<HostStreamSource> NewPipeServer(const std::string&) { return nullptr; }

}

}
