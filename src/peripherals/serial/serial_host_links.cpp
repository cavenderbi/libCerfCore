#include "serial_host_links.h"

#include "host_serial_forward.h"
#include "host_stream_link.h"
#include "serial_link_spec.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include "../../platform/host_pipe_server.h"
#include "../../platform/host_pseudo_terminal.h"
#include "../../platform/host_tcp_sources.h"

#include <utility>

namespace cerfcore {

REGISTER_SERVICE(SerialHostLinks);

std::unique_ptr<HostIoEndpoint> SerialHostLinks::NewEndpoint(const SerialLinkSpec& spec) {
    std::unique_ptr<host_platform::HostStreamSource> source;
    switch (spec.kind) {
        case SerialLinkKind::kHostPort:       return std::make_unique<HostSerialForward>(spec.name, emu_);
        case SerialLinkKind::kTcpListen:      source = host_platform::NewTcpListener(spec.name, spec.port); break;
        case SerialLinkKind::kTcpConnect:     source = host_platform::NewTcpConnector(spec.name, spec.port); break;
        case SerialLinkKind::kPipe:           source = host_platform::NewPipeServer(spec.name); break;
        case SerialLinkKind::kPseudoTerminal: source = host_platform::NewPseudoTerminal(); break;
    }
    if (!source) return nullptr;
    return std::make_unique<HostStreamLink>(std::move(source), emu_);
}

SerialHostLinks::Link SerialHostLinks::Make(const std::string& link) {
    const SerialLinkSpec spec = SerialLinkSpec::Parse(link);
    Link                 made;
    made.facts = SerialLinkFacts{spec.kind, spec.Address()};

    std::unique_ptr<HostIoEndpoint> endpoint = NewEndpoint(spec);
    if (!endpoint) {
        LOG(Caution, "[SerialLink] this host has no '%s' links\n", link.c_str());
        made.failure = HostSideFailure{"link_unsupported", 0, made.facts.host_port};
        return made;
    }
    uint32_t error = 0;
    if (!endpoint->Start(error)) {
        LOG(Caution, "[SerialLink] cannot open %s (err %u)\n", link.c_str(), error);
        made.failure = HostSideFailure{"link_open_failed", error, made.facts.host_port};
        return made;
    }
    made.facts.host_port = endpoint->Address();
    made.endpoint        = std::move(endpoint);
    return made;
}

}
