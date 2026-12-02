#pragma once

#include "host_pen_target.h"
#include "host_pen_touch_input.h"

namespace cerfcore {

class HostPenTargetTouchInput : public HostPenTouchInput, public TouchContacts {
public:
    using HostPenTouchInput::HostPenTouchInput;

    TouchContacts* Contacts() final { return target_->TakesContacts() ? this : nullptr; }

    void ContactDown(uint8_t contact, int x, int y) final { QueueContactDown(contact, x, y); }
    void ContactMove(uint8_t contact, int x, int y) final { TrackContact(contact, x, y); }
    void ContactUp(uint8_t contact) final { QueueContactUp(contact); }

protected:
    virtual HostPenTarget& Target() = 0;

    void OnTouchReady() final;
    void ApplyHostPen(const HostPen& pen) final { target_->ApplyPen(pen); }

private:
    HostPenTarget* target_ = nullptr;
};

}
