#pragma once

#include <cerfcore/core/service.h>

#include "../../peripherals/rtc/bcd_calendar.h"

#include <cstdint>

namespace cerfcore {

class Hd6417096ClockSeed : public Service {
public:
    using Service::Service;

    virtual uint64_t SecondsAt(const BcdCalendar::HostDate& host) = 0;
};

}
