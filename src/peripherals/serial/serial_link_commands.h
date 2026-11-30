#pragma once

#include <cerfcore/core/service.h>
#include <cerfcore/host/machine_socket.h>

#include <functional>
#include <string>
#include <vector>

namespace cerfcore {

class SerialLinkCommands : public Service {
public:
    using Service::Service;
    using Plug = std::function<void(const std::string& link)>;
    using Fail = std::function<void(const char* reason, std::string subject)>;

    std::vector<InsertCommand> Commands() const;
    void Run(MachineObject& socket, const std::string& command_id, const std::string& argument, Plug plug,
             Fail fail);

private:
    void AskTcp(MachineObject& socket, const char* request_id, SerialLinkKind kind, Plug plug, Fail fail);
    void AskPipe(MachineObject& socket, Plug plug);
};

}
