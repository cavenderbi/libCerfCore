#pragma once

#include "usb_device_port.h"

#include <cstdint>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

enum class UsbTransferStatus : uint8_t { kPending, kDone, kStall, kNoResponse, kBabble };

struct UsbTransfer {
    uint32_t             tag         = 0u;
    uint32_t             ep          = 0u;
    bool                 in          = false;
    bool                 control     = false;
    bool                 zero_packet = false;
    uint8_t              setup[UsbDevicePort::kSetupBytes] = {};
    std::vector<uint8_t> data;
    uint32_t             actual = 0u;
    uint8_t              stage  = 0u;

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);
};

class UsbHostTransfers {
public:
    explicit UsbHostTransfers(UsbDevicePort& port) : port_(port) {}

    UsbTransferStatus Advance(UsbTransfer& t);

private:
    UsbTransferStatus Control(UsbTransfer& t);
    UsbTransferStatus ReadPackets(UsbTransfer& t, uint32_t length);
    UsbTransferStatus WritePackets(UsbTransfer& t, uint32_t length);
    UsbTransferStatus StatusStage(UsbTransfer& t, bool data_in);

    static UsbTransferStatus Failure(UsbHandshake handshake);

    UsbDevicePort& port_;
};

}
