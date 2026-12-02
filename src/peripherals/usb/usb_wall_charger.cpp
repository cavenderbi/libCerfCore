#include "usb_wall_charger.h"

#include <memory>

namespace cerfcore {

namespace {

constexpr char kName[]   = "Wall charger";
constexpr char kInsert[] = "insert";

}

UsbHostType UsbWallCharger::Type() {
    UsbHostType type;
    type.insertable = InsertableType{kTypeId, kName, {InsertCommand{kInsert, {}}}};
    type.create     = [](const std::string&) { return std::make_unique<UsbWallCharger>(); };
    return type;
}

InsertedItem UsbWallCharger::Item() const { return InsertedItem{kTypeId, kName, NoCardFacts{}}; }

bool UsbWallCharger::Open(UsbHostLink&, Lost, UsbHostFailure&) { return true; }

void UsbWallCharger::Close() {}

void UsbWallCharger::SaveState(StateWriter&) const {}

void UsbWallCharger::RestoreState(StateReader&) {}

void UsbWallCharger::LinkEnumerated(const UsbEnumeration&) {}

void UsbWallCharger::LinkLost() {}

void UsbWallCharger::TransferDone(const UsbTransfer&, UsbTransferStatus) {}

}
