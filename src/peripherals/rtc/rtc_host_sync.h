#pragma once

#include <cerfcore/core/callback_list.h>
#include <cerfcore/core/service.h>

#include "../../execution/guest_cycle_clock.h"
#include "bcd_calendar.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>

namespace cerfcore {

class RtcHostSync : public Service {
public:
    using Service::Service;

    struct CountStart {
        uint32_t year          = 0;
        uint32_t first_day     = 0;
        bool     rom_keeps_day = false;

        bool operator==(const CountStart&) const = default;
    };

    bool ShouldRegister() override;
    void OnReady() override;

    void RegisterTarget(std::function<void(const BcdCalendar::HostDate&, uint32_t)> fn);
    bool RegisterCounterTarget(uint64_t span_seconds, std::function<uint64_t()> count_seconds,
                               std::function<void(uint64_t)> fn);
    bool HostTime(BcdCalendar::HostDate& host, uint32_t& year) const;
    void GuestSetTime();

private:
    bool       Enabled() const;
    CountStart Start() const;
    bool       CountForHost(const BcdCalendar::HostDate& host, uint64_t span, const CountStart& start,
                            uint64_t count_now, uint64_t& seconds) const;
    void       Apply(const char* moment);
    void       OnConfigRefresh();
    void       OnPauseChange();

    CallbackList<const BcdCalendar::HostDate&, uint32_t> targets_;
    std::optional<uint32_t>                              year_base_;
    bool                                                 enabled_ = false;
    CountStart                                           start_;
    std::atomic<bool>                                    paused_{false};
    GuestCycleClock::Event*                              guest_write_ev_ = nullptr;
};

}
