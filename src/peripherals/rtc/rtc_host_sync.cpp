#include "rtc_host_sync.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/board_database.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/device_config_refresh.h>
#include <cerfcore/core/log.h>
#include <cerfcore/host/emulation_pause.h>
#include <cerfcore/host/guest_deep_sleep.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/hibernation.h>
#include <cerfcore/state/state_boot_gate.h>
#include "../../boards/rtc_host_sync_param_id.h"
#include "../../boards/rtc_start_year_param_id.h"
#include "../../core/board_config.h"
#include "../../core/deferred_jobs.h"

#include <chrono>
#include <string_view>
#include <utility>

namespace cerfcore {

REGISTER_SERVICE(RtcHostSync);

namespace {

using CountStart = RtcHostSync::CountStart;

constexpr std::pair<std::string_view, bool>       kSyncLevels[] = {{"off", false}, {"on", true}};
constexpr std::pair<std::string_view, CountStart> kCountStarts[] = {
    {"rom_day", {0u, 0u, true}},       {"1850", {1850u, 0u, false}}, {"1900", {1900u, 0u, false}},
    {"1901", {1901u, 0u, false}},      {"1950", {1950u, 0u, false}}, {"1970", {1970u, 0u, false}},
    {"1980_day1", {1980u, 1u, false}}, {"2003", {2003u, 0u, false}}, {"2010", {2010u, 0u, false}}};
constexpr uint32_t kYearsPerRtcYear = 100u;
constexpr int64_t  kRtcCountPeriodNs = 1000000000;
constexpr uint64_t kSecondsPerDay    = std::chrono::seconds(std::chrono::days(1)).count();

uint64_t SecondsOfDay(const BcdCalendar::HostDate& host) {
    return static_cast<uint64_t>(
        (std::chrono::hours(host.hour) + std::chrono::minutes(host.min) + std::chrono::seconds(host.sec)).count());
}

}

bool RtcHostSync::ShouldRegister() { return emu_.TryGet<BoardContext>() != nullptr; }

void RtcHostSync::OnReady() {
    year_base_  = emu_.Get<BoardDatabase>().FindBoard(emu_.Get<BoardContext>().GetBoardId())->rtc_year_base;
    enabled_    = Enabled();
    start_      = Start();
    guest_write_ev_ = emu_.Get<GuestCycleClock>().Add([this] { Apply("guest time write"); });
    emu_.Get<StateBootGate>().RegisterColdStartListener([this] { Apply("cold start"); });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] {
        emu_.Get<GuestCycleClock>().Disarm(guest_write_ev_);
        Apply("restore");
    });
    emu_.Get<GuestCpuReset>().RegisterResetReleaseListener([this] {
        const auto&         reset = emu_.Get<GuestCpuReset>();
        const ResetLineKind kind  = reset.DeliveringKind();
        if (reset.DeliveredResetWasResume()) return;
        if (kind == ResetLineKind::Rtc) Apply("power-on reset");
        if (kind == ResetLineKind::Watchdog) Apply("watchdog reset");
    });
    emu_.Get<DeviceConfigRefresh>().RegisterListener([this] { OnConfigRefresh(); });
    emu_.Get<EmulationPause>().RegisterChangeListener([this] { OnPauseChange(); });
}

void RtcHostSync::RegisterTarget(std::function<void(const BcdCalendar::HostDate&, uint32_t)> fn) {
    targets_.Add(std::move(fn));
}

bool RtcHostSync::RegisterCounterTarget(uint64_t span_seconds, std::function<uint64_t()> count_seconds,
                                        std::function<void(uint64_t)> fn) {
    if (!emu_.Get<BoardConfig>().HasLive(BoardConfigParamId::RtcStartYear)) return false;
    targets_.Add([this, span_seconds, count = std::move(count_seconds), fn = std::move(fn)](
                     const BcdCalendar::HostDate& host, uint32_t) {
        const CountStart start   = Start();
        uint64_t         seconds = 0;
        if (!CountForHost(host, span_seconds, start, start.rom_keeps_day ? count() : 0u, seconds)) return;
        fn(seconds);
    });
    return true;
}

bool RtcHostSync::CountForHost(const BcdCalendar::HostDate& host, uint64_t span, const CountStart& start,
                               uint64_t count_now, uint64_t& seconds) const {
    if (!start.rom_keeps_day) {
        if (!BcdCalendar::SecondsSinceYear(start.year, host, seconds) ||
            seconds + start.first_day * kSecondsPerDay >= span) {
            LOG(SocRtc, "[RTCSYNC] host year %u does not fit an RTC count from %u\n", host.year, start.year);
            return false;
        }
        seconds += start.first_day * kSecondsPerDay;
        LOG(SocRtc, "[RTCSYNC] counter from %u-01-01 as day %u: %llu s\n", start.year, start.first_day,
            static_cast<unsigned long long>(seconds));
        return true;
    }
    seconds = count_now - count_now % kSecondsPerDay + SecondsOfDay(host);
    if (seconds > count_now + kSecondsPerDay / 2u && seconds >= kSecondsPerDay) {
        seconds -= kSecondsPerDay;
    } else if (seconds + kSecondsPerDay / 2u < count_now) {
        seconds += kSecondsPerDay;
    }
    if (seconds >= span) {
        LOG(SocRtc, "[RTCSYNC] the time of day does not fit the RTC count %llu\n",
            static_cast<unsigned long long>(count_now));
        return false;
    }
    LOG(SocRtc, "[RTCSYNC] counter on the day the ROM keeps: %llu s (was %llu s)\n",
        static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(count_now));
    return true;
}

void RtcHostSync::GuestSetTime() {
    if (!Enabled()) return;
    auto& clock = emu_.Get<GuestCycleClock>();
    clock.Arm(guest_write_ev_, clock.CycleAfterNs(kRtcCountPeriodNs));
}

CountStart RtcHostSync::Start() const {
    const auto& config = emu_.Get<BoardConfig>();
    if (!config.HasLive(BoardConfigParamId::RtcStartYear)) return {};
    return config.LiveEnum(BoardConfigParamId::RtcStartYear, kCountStarts);
}

bool RtcHostSync::HostTime(BcdCalendar::HostDate& host, uint32_t& year) const {
    host = BcdCalendar::HostNow();
    if (!year_base_) {
        year = host.year % kYearsPerRtcYear;
        return true;
    }
    if (host.year < *year_base_ || host.year - *year_base_ >= kYearsPerRtcYear) {
        LOG(SocRtc, "[RTCSYNC] host year %u is outside the RTC years %u-%u of this board\n", host.year,
            *year_base_, *year_base_ + kYearsPerRtcYear - 1u);
        return false;
    }
    year = host.year - *year_base_;
    return true;
}

bool RtcHostSync::Enabled() const {
    const auto& config = emu_.Get<BoardConfig>();
    return config.HasLive(BoardConfigParamId::RtcHostSync) &&
           config.LiveEnum(BoardConfigParamId::RtcHostSync, kSyncLevels);
}

void RtcHostSync::Apply(const char* moment) {
    if (!Enabled()) return;
    BcdCalendar::HostDate host;
    uint32_t              year = 0;
    if (!HostTime(host, year)) return;
    LOG(SocRtc, "[RTCSYNC] %s: host %04u-%02u-%02u %02u:%02u:%02u, RTC year %02u\n", moment, host.year,
        host.month, host.date, host.hour, host.min, host.sec, year);
    targets_.Call(host, year);
    emu_.Get<GuestDeepSleep>().RefreshParkWakeDue();
}

void RtcHostSync::OnConfigRefresh() {
    const bool       now    = Enabled();
    const CountStart start  = Start();
    const char*      moment = !enabled_ ? "switched on" : "start year changed";
    const bool       apply  = now && (!enabled_ || start != start_);
    enabled_ = now;
    start_   = start;
    if (apply) emu_.Get<DeferredJobs>().PostToGuestThread([this, moment] { Apply(moment); });
}

void RtcHostSync::OnPauseChange() {
    const bool now = emu_.Get<EmulationPause>().IsPaused();
    if (paused_.exchange(now) && !now) emu_.Get<DeferredJobs>().PostToGuestThread([this] { Apply("pause end"); });
}

}
