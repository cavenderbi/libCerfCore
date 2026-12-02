#include <cerfcore/host/touch_input.h>

#include "../core/deferred_jobs.h"

#include <cerfcore/core/cerf_emulator.h>

namespace cerfcore {

namespace {

constexpr uint32_t kEveryContact = ~0u;

}

HostPointerInputLock& TouchInput::Lock() const { return emu_.Get<HostPointerInputLock>(); }

void TouchInput::Down(int x, int y) {
    pen_held_.store(true, std::memory_order_release);
    emu_.Get<DeferredJobs>().PostToGuestThread([this, x, y] { PenDown(x, y); });
}

void TouchInput::Move(int x, int y) {
    emu_.Get<DeferredJobs>().PostToGuestThread([this, x, y] { PenMove(x, y); });
}

void TouchInput::Up(int x, int y) {
    pen_held_.store(false, std::memory_order_release);
    emu_.Get<DeferredJobs>().PostToGuestThread([this, x, y] { PenUp(x, y); });
}

void TouchInput::Lost() {
    pen_held_.store(false, std::memory_order_release);
    emu_.Get<DeferredJobs>().PostToGuestThread([this] { CaptureLost(); });
}

void TouchInput::Contact(TouchContacts& sink, uint8_t contact, HostPointerEvent::Kind kind, int x, int y) {
    using Kind         = HostPointerEvent::Kind;
    TouchContacts* to  = &sink;
    const uint32_t bit = 1u << contact;
    auto&          jobs = emu_.Get<DeferredJobs>();
    if (kind == Kind::kDown) {
        contacts_held_.fetch_or(bit, std::memory_order_acq_rel);
        jobs.PostToGuestThread([to, contact, x, y] { to->ContactDown(contact, x, y); });
    } else if (kind == Kind::kMove) {
        if ((contacts_held_.load(std::memory_order_acquire) & bit) == 0u) return;
        jobs.PostToGuestThread([to, contact, x, y] { to->ContactMove(contact, x, y); });
    } else if (kind == Kind::kUp || kind == Kind::kCaptureLost) {
        if ((contacts_held_.fetch_and(~bit, std::memory_order_acq_rel) & bit) == 0u) return;
        jobs.PostToGuestThread([to, contact] { to->ContactUp(contact); });
    }
}

void TouchInput::LiftContacts(uint32_t mask) {
    const uint32_t held = contacts_held_.fetch_and(~mask, std::memory_order_acq_rel) & mask;
    if (held == 0u) return;
    TouchContacts* to = Contacts();
    for (uint8_t contact = 1u; contact < TouchContacts::kMaxContacts; ++contact) {
        if ((held & (1u << contact)) == 0u) continue;
        emu_.Get<DeferredJobs>().PostToGuestThread([to, contact] { to->ContactUp(contact); });
    }
}

ContactRoute TouchInput::OnContact(uint32_t producer, uint8_t contact, HostPointerEvent::Kind kind, int x, int y) {
    TouchContacts* sink = Contacts();
    if (!sink || contact == 0u || contact >= TouchContacts::kMaxContacts) return ContactRoute::kNotTaken;
    const bool held  = (contacts_held_.load(std::memory_order_acquire) & (1u << contact)) != 0u;
    const bool other = held && contact_owner_[contact] != producer;
    if (other) return ContactRoute::kHeldByOther;
    if (kind == HostPointerEvent::Kind::kDown) {
        if (held) return ContactRoute::kAlreadyDown;
        contact_owner_[contact] = producer;
    }
    Lock().RunUnlessHeld([&] { Contact(*sink, contact, kind, x, y); });
    return ContactRoute::kTaken;
}

void TouchInput::OnContactsLost() {
    Lock().RunUnlessHeld([&] { LiftContacts(kEveryContact); });
}

void TouchInput::OnContactsLost(uint32_t producer) {
    uint32_t mask = 0u;
    for (uint8_t contact = 1u; contact < TouchContacts::kMaxContacts; ++contact) {
        if (contact_owner_[contact] == producer) mask |= 1u << contact;
    }
    Lock().RunUnlessHeld([&] { LiftContacts(mask); });
}

void TouchInput::OnPenDown(int x, int y) {
    Lock().RunUnlessHeld([&] { Down(x, y); });
}

void TouchInput::OnPenMove(int x, int y) {
    Lock().RunUnlessHeld([&] { Move(x, y); });
}

void TouchInput::OnPenUp(int x, int y) {
    Lock().RunUnlessHeld([&] { Up(x, y); });
}

void TouchInput::OnCaptureLost() {
    Lock().RunUnlessHeld([&] { Lost(); });
}

void TouchInput::OnPenDown(const HostPointerInputLock::Hold& hold, int x, int y) {
    Lock().RunIfAdmitted(hold, [&] { Down(x, y); });
}

void TouchInput::OnPenMove(const HostPointerInputLock::Hold& hold, int x, int y) {
    Lock().RunIfAdmitted(hold, [&] { Move(x, y); });
}

void TouchInput::OnPenUp(const HostPointerInputLock::Hold& hold, int x, int y) {
    Lock().RunIfAdmitted(hold, [&] { Up(x, y); });
}

void TouchInput::ReleaseHeld(const HostPointerInputLock::Hold& hold) {
    if (!Lock().HeldBy(hold)) return;
    if (pen_held_.load(std::memory_order_acquire)) Lost();
    LiftContacts(kEveryContact);
}

}
