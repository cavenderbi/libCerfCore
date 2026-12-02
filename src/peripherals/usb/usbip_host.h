#pragma once

#include "usb_host.h"
#include "usbip_server.h"

#include <memory>
#include <string>

namespace cerfcore {

class CerfEmulator;

class UsbIpHost final : public UsbHost {
public:
    UsbIpHost(CerfEmulator& emu, std::string requested);

    static UsbHostType Type(CerfEmulator& emu);

    InsertedItem Item() const override;
    bool         Open(UsbHostLink& link, Lost lost, UsbHostFailure& failure) override;
    void         Close() override;
    bool         ResumesLink() const override { return false; }
    void         SaveState(StateWriter& w) const override;
    void         RestoreState(StateReader& r) override;

private:
    void LinkEnumerated(const UsbEnumeration& enumeration) override;
    void LinkLost() override;
    void TransferDone(const UsbTransfer& transfer, UsbTransferStatus status) override;

    std::string                  requested_;
    std::string                  open_;
    std::shared_ptr<UsbIpServer> server_;
};

}
