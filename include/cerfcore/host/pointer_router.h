#pragma once

#include "../core/service.h"
#include "host_pointer_event.h"
#include "machine_object.h"
#include "source_selection.h"
#include "touch_input.h"

#include <cstdint>
#include <string>

namespace cerfcore {

class PointerSource;

class PointerRouter : public Service, public MachineObject, public SourceSelection<PointerSource> {
public:
    using Service::Service;

    void OnReady() override;

    std::string       ObjectId() const override { return "pointer"; }
    static constexpr char kObjectName[] = "Pointing device";
    std::string       ObjectName() const override { return kObjectName; }
    MachineObjectKind ObjectKind() const override { return MachineObjectKind::kPointer; }
    void              SaveObjectState(StateWriter& w) const override;
    void              RestoreObjectState(StateReader& r) override;

    uint32_t AddProducer() { return next_producer_++; }
    bool     Route(uint32_t producer, const HostPointerEvent& event);
    ContactRoute RouteContact(uint32_t producer, uint8_t contact, HostPointerEvent::Kind kind, int x, int y);
    bool     ActiveTakesContacts();
    void     ReleaseLost(uint32_t producer, const HostPointerEvent& event);
    void     ReleaseLostRelative(const HostPointerEvent& event);
    void     OnRelativeMove(int dx, int dy, uint32_t buttons);
    uint32_t RelativeButtons() const { return relative_buttons_; }
    bool     PressHeld() const { return pen_down_ || pointer_buttons_ != 0; }
    bool     PressHeldBy(uint32_t producer) const { return PressHeld() && press_owner_ == producer; }
    bool     HeldByOther(uint32_t producer) const;
    void     ReleasePen();
    void     ReleasePenOf(uint32_t producer);
    void     ReleasePointerButtons();
    void     ReleaseRelative();

    static uint32_t RelativeButtonsOf(uint32_t held);

private:
    void            SelectionChanged() override { Changed(); }
    bool            RoutePress(const HostPointerEvent& event);
    bool            Busy() const;
    void            ForgetOwner();
    static uint32_t HeldAfter(const HostPointerEvent& event);
    bool            RouteStylus(const HostPointerEvent& event);
    bool            RoutePointer(const HostPointerEvent& event);
    void            LiftPen(const HostPointerEvent& event);
    static uint32_t PointerButtonsOf(uint32_t held);

    bool     pen_down_         = false;
    uint32_t pointer_buttons_  = 0;
    uint32_t relative_buttons_ = 0;
    uint32_t press_owner_      = 0;
    uint32_t next_producer_    = 1;
};

}
