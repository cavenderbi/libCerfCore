#include "pen_zone_contact.h"

namespace cerfcore {

void PenZoneContact::Apply(const HostPenInput::Pen& pen) {
    if (pen.kind == HostPenInput::kZoneDown || pen.kind == HostPenInput::kZoneUp) {
        Zone(pen.kind == HostPenInput::kZoneDown,
             Point{static_cast<uint16_t>(pen.x), static_cast<uint16_t>(pen.y)});
        return;
    }
    Host(pen.kind == HostPenInput::kPenDown);
}

void PenZoneContact::Host(bool down) {
    if (down && !host_down_) zone_newest_ = false;
    host_down_ = down;
}

void PenZoneContact::Zone(bool down, Point at) {
    if (!down) {
        zone_down_ = false;
        return;
    }
    if (!zone_down_) zone_newest_ = true;
    zone_down_ = true;
    zone_      = at;
}

void PenZoneContact::Clear() {
    host_down_   = false;
    zone_down_   = false;
    zone_newest_ = false;
    zone_        = Point{};
}

bool PenZoneContact::Down() const { return host_down_ || zone_down_; }

bool PenZoneContact::ZoneGivesPosition() const { return zone_down_ && (zone_newest_ || !host_down_); }

PenZoneContact::Point PenZoneContact::ZonePoint() const { return zone_; }

}
