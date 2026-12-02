#pragma once

#include <cerfcore/host/machine_requests.h>
#include <cerfcore/host/machine_socket.h>
#include "usb_host_link.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

enum class UsbCable : uint8_t { kNone, kCharger, kHostPort };

struct UsbHostFailure {
    const char* reason = nullptr;
    uint32_t    code   = 0u;
    std::string subject;
};

class UsbHost : public UsbHostLinkClient {
public:
    using Lost = std::function<void(UsbHostFailure failure)>;

    virtual ~UsbHost() = default;

    virtual InsertedItem Item() const = 0;
    virtual bool         Open(UsbHostLink& link, Lost lost, UsbHostFailure& failure) = 0;
    virtual void         Close() = 0;
    virtual bool         ResumesLink() const = 0;
    virtual UsbCable     Cable() const { return UsbCable::kHostPort; }
    virtual void         SaveState(StateWriter& w) const = 0;
    virtual void         RestoreState(StateReader& r) = 0;
};

struct UsbHostType {
    InsertableType                                                     insertable;
    const char*                                                        request_id   = nullptr;
    MachineRequestKind                                                 request_kind = MachineRequestKind::kText;
    const char*                                                        recommended  = nullptr;
    std::vector<std::string>                                           extensions;
    std::function<std::unique_ptr<UsbHost>(const std::string& answer)> create;
};

}
