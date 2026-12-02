#pragma once

#include "host_pen_input.h"

#include <cstdint>

namespace cerfcore {

class PenZoneContact {
public:
    struct Point {
        uint16_t x = 0u;
        uint16_t y = 0u;
    };

    void Apply(const HostPenInput::Pen& pen);
    void Host(bool down);
    void Zone(bool down, Point at);
    void Clear();

    bool  Down() const;
    bool  ZoneGivesPosition() const;
    Point ZonePoint() const;

private:
    bool  host_down_   = false;
    bool  zone_down_   = false;
    bool  zone_newest_ = false;
    Point zone_;
};

}
