#pragma once

#include "usb_host.h"

namespace cerfcore {

class UsbWallCharger final : public UsbHost {
public:
    static constexpr char kTypeId[] = "wall_charger";

    static UsbHostType Type();

    InsertedItem Item() const override;
    bool         Open(UsbHostLink& link, Lost lost, UsbHostFailure& failure) override;
    void         Close() override;
    bool         ResumesLink() const override { return false; }
    UsbCable     Cable() const override { return UsbCable::kCharger; }
    void         SaveState(StateWriter& w) const override;
    void         RestoreState(StateReader& r) override;

private:
    void LinkEnumerated(const UsbEnumeration& enumeration) override;
    void LinkLost() override;
    void TransferDone(const UsbTransfer& transfer, UsbTransferStatus status) override;
};

}
