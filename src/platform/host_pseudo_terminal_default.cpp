#include "host_pseudo_terminal.h"

namespace cerfcore {

namespace host_platform {

bool PseudoTerminalsAvailable() { return false; }

std::unique_ptr<HostStreamSource> NewPseudoTerminal() { return nullptr; }

}

}
