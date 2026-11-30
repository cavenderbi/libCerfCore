#include "serial_link_commands.h"

#include "serial_link_spec.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/device_config.h>
#include <cerfcore/host/machine_requests.h>
#include "../../platform/host_pipe_server.h"
#include "../../platform/host_pseudo_terminal.h"
#include "../../platform/host_serial_port_list.h"

#include <optional>
#include <utility>

namespace cerfcore {

namespace {

constexpr char kInsert[]            = "insert";
constexpr char kTcpListen[]         = "tcp_listen";
constexpr char kTcpConnect[]        = "tcp_connect";
constexpr char kPipe[]              = "pipe";
constexpr char kPseudoTerminal[]    = "pty";
constexpr char kTcpListenRequest[]  = "serial_tcp_listen";
constexpr char kTcpConnectRequest[] = "serial_tcp_connect";
constexpr char kPipeRequest[]       = "serial_pipe";
constexpr char kTcpRecommended[]    = "127.0.0.1:9991";

}

REGISTER_SERVICE(SerialLinkCommands);

std::vector<InsertCommand> SerialLinkCommands::Commands() const {
    std::vector<InsertCommand> commands;
    const std::vector<std::string> ports = host_platform::EnumerateSerialPorts();
    if (!ports.empty()) {
        InsertCommand insert{kInsert, {}};
        for (const std::string& port : ports) insert.arguments.push_back(InsertArgument{port, port});
        commands.push_back(std::move(insert));
    }
    commands.push_back(InsertCommand{kTcpListen, {}});
    commands.push_back(InsertCommand{kTcpConnect, {}});
    if (host_platform::PipeServersAvailable()) commands.push_back(InsertCommand{kPipe, {}});
    if (host_platform::PseudoTerminalsAvailable()) commands.push_back(InsertCommand{kPseudoTerminal, {}});
    return commands;
}

void SerialLinkCommands::Run(MachineObject& socket, const std::string& command_id, const std::string& argument,
                             Plug plug, Fail fail) {
    if (command_id == kInsert) {
        plug(argument);
        return;
    }
    if (command_id == kTcpListen) {
        AskTcp(socket, kTcpListenRequest, SerialLinkKind::kTcpListen, std::move(plug), std::move(fail));
        return;
    }
    if (command_id == kTcpConnect) {
        AskTcp(socket, kTcpConnectRequest, SerialLinkKind::kTcpConnect, std::move(plug), std::move(fail));
        return;
    }
    if (command_id == kPipe) {
        AskPipe(socket, std::move(plug));
        return;
    }
    plug(SerialLinkSpec{SerialLinkKind::kPseudoTerminal, {}, 0}.Text());
}

void SerialLinkCommands::AskTcp(MachineObject& socket, const char* request_id, SerialLinkKind kind, Plug plug,
                                Fail fail) {
    MachineRequest request;
    request.kind             = MachineRequestKind::kText;
    request.id               = request_id;
    request.object           = &socket;
    request.recommended_text = kTcpRecommended;
    emu_.Get<MachineRequests>().Ask(
        std::move(request), [kind, plug = std::move(plug), fail = std::move(fail)](const MachineReply& reply) {
            if (reply.cancelled) return;
            const std::optional<SerialLinkSpec> spec = SerialLinkSpec::Tcp(kind, reply.text);
            if (!spec) {
                fail("link_address_invalid", reply.text);
                return;
            }
            plug(spec->Text());
        });
}

void SerialLinkCommands::AskPipe(MachineObject& socket, Plug plug) {
    MachineRequest request;
    request.kind             = MachineRequestKind::kText;
    request.id               = kPipeRequest;
    request.object           = &socket;
    request.recommended_text = host_platform::DefaultPipeName(
        "cerf-" + emu_.Get<DeviceConfig>().device_name + "-" + socket.ObjectId());
    emu_.Get<MachineRequests>().Ask(std::move(request), [plug = std::move(plug)](const MachineReply& reply) {
        if (reply.cancelled) return;
        plug(SerialLinkSpec{SerialLinkKind::kPipe, reply.text, 0}.Text());
    });
}

}
