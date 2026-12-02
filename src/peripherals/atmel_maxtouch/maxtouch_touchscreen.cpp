#include "maxtouch_touchscreen.h"

#include "maxtouch_controller.h"
#include "maxtouch_display_area.h"
#include "maxtouch_wiring.h"
#include <cerfcore/core/cerf_emulator.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <span>
#include <utility>

namespace cerfcore {

namespace {

constexpr uint8_t kDisMove = 0x10u;
constexpr uint8_t kDisRel  = 0x20u;
constexpr uint8_t kDisPrss = 0x40u;

constexpr uint8_t kSwitch  = 0x01u;
constexpr uint8_t kInvertX = 0x02u;
constexpr uint8_t kInvertY = 0x04u;

constexpr uint8_t kRelUpdate = 0x40u;

constexpr uint8_t kPress   = 0x40u;
constexpr uint8_t kRelease = 0x20u;
constexpr uint8_t kMove    = 0x10u;

constexpr uint8_t kDeepSleep = 0u;
constexpr uint8_t kFreeRun   = 255u;

constexpr int64_t  kNsPerMs           = 1'000'000;
constexpr int64_t  kNsPerSecond       = 1'000'000'000;
constexpr int64_t  kActiveToIdleStep  = 200 * kNsPerMs;
constexpr uint16_t kIntegrationMax    = 255u;
constexpr uint16_t kReleaseCyclesMin  = 3u;
constexpr int64_t  kJumpUnit          = 8;

constexpr uint32_t kPlateMax = 0xFFFFu;

uint32_t PlateShare(uint32_t part, uint32_t whole) { return kPlateMax * part / whole; }

uint16_t Scale(uint32_t plate, uint16_t range) {
    return static_cast<uint16_t>((plate * range + kPlateMax / 2u) / kPlateMax);
}

int64_t SquaredDistance(uint16_t ax, uint16_t ay, uint16_t bx, uint16_t by) {
    const int64_t dx = static_cast<int64_t>(ax) - bx;
    const int64_t dy = static_cast<int64_t>(ay) - by;
    return dx * dx + dy * dy;
}

double CurvePeriodNs(const MaxTouchFreeRunCurve& curve, uint8_t touches) {
    return static_cast<double>(kNsPerSecond) / curve.hz_by_touches[touches];
}

int64_t FreeRunPeriodNs(std::span<const MaxTouchFreeRunCurve> curves, uint8_t touches, uint8_t x_size) {
    const double x  = std::clamp<double>(x_size, curves.front().x_size, curves.back().x_size);
    size_t       lo = 0u;
    while (lo + 2u < curves.size() && curves[lo + 1u].x_size < x) ++lo;
    const MaxTouchFreeRunCurve& a     = curves[lo];
    const MaxTouchFreeRunCurve& b     = curves[lo + 1u];
    const double                share = (x - a.x_size) / (b.x_size - a.x_size);
    const double                low   = CurvePeriodNs(a, touches);
    return std::llround(low + (CurvePeriodNs(b, touches) - low) * share);
}

}

bool MaxTouchTouchscreen::ShouldRegister() { return emu_.TryGet<MaxTouchWiring>() != nullptr; }

void MaxTouchTouchscreen::OnReady() {
    auto& clock = emu_.Get<GuestCycleClock>();
    event_      = clock.Add([this] { Acquire(); });
    clock.RegisterRateListener([this] {
        if (armed_) Arm(due_ns_);
    });
}

void MaxTouchTouchscreen::ApplyPen(const HostPenInput::Pen& pen) {
    if (pen.kind == HostPenInput::kZoneDown) {
        const auto    area  = emu_.Get<MaxTouchDisplayArea>().DisplayArea();
        ContactInput& space = contacts_[kSpaceContact];
        space.plate_x       = PlateShare(static_cast<uint32_t>(pen.x), area.touch_width);
        space.plate_y       = PlateShare(static_cast<uint32_t>(pen.y), area.touch_height);
        space.down          = true;
    } else if (pen.kind == HostPenInput::kZoneUp) {
        contacts_[kSpaceContact].down = false;
    } else if (pen.kind == HostPenInput::kContactDown || pen.kind == HostPenInput::kContactUp) {
        contacts_[pen.contact].down = pen.kind == HostPenInput::kContactDown;
    } else {
        contacts_[kHostContact].down = pen.kind == HostPenInput::kPenDown;
    }
    Schedule();
}

void MaxTouchTouchscreen::ResetPen() {
    for (ContactInput& c : contacts_) c.down = false;
    Schedule();
}

void MaxTouchTouchscreen::PressTouchSpace(uint16_t x, uint16_t y) { QueuePen(HostPenInput::ZoneEdge(true, x, y)); }

void MaxTouchTouchscreen::ReleaseTouchSpace() { QueuePen(HostPenInput::ZoneEdge(false, 0, 0)); }

bool MaxTouchTouchscreen::Down() const { return DownContacts() != 0u; }

uint8_t MaxTouchTouchscreen::DownContacts() const {
    return static_cast<uint8_t>(
        std::count_if(contacts_.begin(), contacts_.end(), [](const ContactInput& c) { return c.down; }));
}

int MaxTouchTouchscreen::Owner(uint8_t slot) const {
    for (uint8_t c = 0u; c < kContacts; ++c) {
        if (contacts_[c].slot == slot) return c;
    }
    return -1;
}

uint8_t MaxTouchTouchscreen::TrackedTouches() const {
    return static_cast<uint8_t>(
        std::count_if(touches_.begin(), touches_.end(), [](const Touch& t) { return t.state != TouchState::kFree; }));
}

int64_t MaxTouchTouchscreen::FreeRunNs(const MaxTouchController& chip) const {
    return FreeRunPeriodNs(chip.Layout().free_run, TrackedTouches(), chip.T9Field(kMxtT9XSizeOff));
}

void MaxTouchTouchscreen::ResetTouch() {
    if (armed_) emu_.Get<GuestCycleClock>().Disarm(event_);
    armed_ = false;
    touches_.fill(Touch{});
    for (ContactInput& c : contacts_) c.slot = -1;
    active_until_ns_ = 0;
    Schedule();
}

void MaxTouchTouchscreen::ConfigChanged() { Schedule(); }

void MaxTouchTouchscreen::ReportAll() {
    auto& chip = emu_.Get<MaxTouchController>();
    if (!chip.TouchscreenScanning() || (chip.T9Field(kMxtT9CtrlOff) & kMxtCtrlRpten) == 0u) return;
    const uint8_t touches = chip.T9Field(kMxtT9NumTouchOff);
    for (uint8_t slot = 0u; slot < touches; ++slot) {
        const Touch& t = touches_[slot];
        if (t.state == TouchState::kDetected) {
            Report(chip, slot, kMxtT9Detect, {t.report_x, t.report_y});
        } else {
            Report(chip, slot, 0u, {});
        }
    }
}

bool MaxTouchTouchscreen::Sleeping() {
    const auto& chip = emu_.Get<MaxTouchController>();
    if (FastDetectIntegration(chip)) return false;
    return chip.T7Field(ActiveMode() ? kMxtT7ActvAcqIntOff : kMxtT7IdleAcqIntOff) == kDeepSleep;
}

void MaxTouchTouchscreen::Schedule() {
    if (armed_ || (!Down() && !Busy())) return;
    const int64_t interval = IntervalNs(emu_.Get<MaxTouchController>());
    if (interval == 0) return;
    Arm(emu_.Get<GuestCycleClock>().NowNs() + interval);
}

void MaxTouchTouchscreen::Arm(int64_t due_ns) {
    auto& clock = emu_.Get<GuestCycleClock>();
    due_ns_     = due_ns;
    armed_      = true;
    clock.Arm(event_, clock.CycleAtNs(due_ns));
}

bool MaxTouchTouchscreen::Busy() const {
    return std::any_of(touches_.begin(), touches_.end(),
                       [](const Touch& t) { return t.state != TouchState::kFree; });
}

bool MaxTouchTouchscreen::FastDetectIntegration(const MaxTouchController& chip) const {
    const uint16_t release = ReleaseCycles(chip);
    return std::any_of(touches_.begin(), touches_.end(), [release](const Touch& t) {
        return t.state == TouchState::kDetecting || (t.state == TouchState::kDetected && t.count < release);
    });
}

bool MaxTouchTouchscreen::ActiveMode() {
    const bool detected = std::any_of(touches_.begin(), touches_.end(),
                                      [](const Touch& t) { return t.state == TouchState::kDetected; });
    return detected || emu_.Get<GuestCycleClock>().NowNs() < active_until_ns_;
}

int64_t MaxTouchTouchscreen::IntervalNs(const MaxTouchController& chip) {
    if (!chip.TouchscreenScanning()) return 0;
    const int64_t free_run = FreeRunNs(chip);
    if (FastDetectIntegration(chip)) return free_run;
    const uint8_t interval = chip.T7Field(ActiveMode() ? kMxtT7ActvAcqIntOff : kMxtT7IdleAcqIntOff);
    if (interval == kDeepSleep) return 0;
    if (interval == kFreeRun) return free_run;
    return interval * kNsPerMs;
}

MaxTouchTouchscreen::Position MaxTouchTouchscreen::Locate(const MaxTouchController& chip, uint8_t contact) const {
    uint32_t surface_x = contacts_[contact].plate_x;
    uint32_t surface_y = contacts_[contact].plate_y;
    if (contact != kSpaceContact) {
        const auto area = emu_.Get<MaxTouchDisplayArea>().DisplayArea();
        const HostPenInput::PanelRange display = {
            0u, static_cast<uint16_t>(PlateShare(area.display_width, area.touch_width)),
            0u, static_cast<uint16_t>(PlateShare(area.display_height, area.touch_height))};
        surface_x = ContactPlatePosition(contact, display, Plate::kX);
        surface_y = ContactPlatePosition(contact, display, Plate::kY);
    }
    const bool     follow_y = emu_.Get<MaxTouchWiring>().XLinesFollowSurfaceY();
    const uint16_t t9       = chip.Start(kMxtT9);
    return {Scale(follow_y ? surface_y : surface_x, chip.ConfigRange(t9 + kMxtT9XRangeOff)),
            Scale(follow_y ? surface_x : surface_y, chip.ConfigRange(t9 + kMxtT9YRangeOff))};
}

bool MaxTouchTouchscreen::Jumped(const Touch& t, const Position& p, const MaxTouchController& chip) const {
    const int64_t limit = chip.T9Field(kMxtT9JumpLimitOff) * kJumpUnit;
    if (limit == 0) return false;
    return SquaredDistance(p.x, p.y, t.raw_x, t.raw_y) > limit * limit;
}

int MaxTouchTouchscreen::Continued(const Position& p, const MaxTouchController& chip) const {
    const uint16_t release = ReleaseCycles(chip);
    int            best    = -1;
    int64_t        nearest = 0;
    for (uint8_t slot = 0u; slot < touches_.size(); ++slot) {
        const Touch& t = touches_[slot];
        if (t.state != TouchState::kDetected || t.count >= release || Owner(slot) >= 0 || Jumped(t, p, chip)) continue;
        const int64_t d = SquaredDistance(p.x, p.y, t.raw_x, t.raw_y);
        if (best < 0 || d < nearest) {
            best    = slot;
            nearest = d;
        }
    }
    return best;
}

int MaxTouchTouchscreen::FreeSlot(const MaxTouchController& chip) const {
    const uint8_t touches = chip.T9Field(kMxtT9NumTouchOff);
    for (uint8_t slot = 0u; slot < touches; ++slot) {
        if (touches_[slot].state == TouchState::kFree) return slot;
    }
    return -1;
}

uint8_t MaxTouchTouchscreen::NextTchdi(const MaxTouchController& chip) const {
    return chip.T9Bytes() > kMxtT9NextTchdiOff ? chip.T9Field(kMxtT9NextTchdiOff) : 0u;
}

uint16_t MaxTouchTouchscreen::DetectCycles(const MaxTouchController& chip, uint8_t slot) const {
    uint16_t limit = std::max<uint16_t>(chip.T9Field(kMxtT9TchdiOff), 1u);
    for (uint8_t i = 0u; i < touches_.size(); ++i) {
        if (i != slot && touches_[i].state == TouchState::kDetected) {
            limit = std::min<uint16_t>(limit + NextTchdi(chip), kIntegrationMax);
            break;
        }
    }
    return static_cast<uint16_t>(limit + 1u);
}

uint16_t MaxTouchTouchscreen::ReleaseCycles(const MaxTouchController& chip) const {
    const uint16_t tchdi = std::max<uint16_t>(chip.T9Field(kMxtT9TchdiOff), 1u);
    const uint16_t limit = std::min<uint16_t>(tchdi + NextTchdi(chip), kIntegrationMax);
    return std::max<uint16_t>(static_cast<uint16_t>(limit + 1u), kReleaseCyclesMin);
}

void MaxTouchTouchscreen::Detect(Touch& t, uint8_t slot, const Position& p, MaxTouchController& chip) {
    t.state            = TouchState::kDetected;
    t.count            = ReleaseCycles(chip);
    t.moved            = 0u;
    t.raw_x            = p.x;
    t.raw_y            = p.y;
    t.report_x         = p.x;
    t.report_y         = p.y;
    const uint8_t ctrl = chip.T9Field(kMxtT9CtrlOff);
    if ((ctrl & kMxtCtrlRpten) != 0u && (ctrl & kDisPrss) == 0u) Report(chip, slot, kMxtT9Detect | kPress, p);
}

void MaxTouchTouchscreen::Follow(Touch& t, uint8_t slot, const Position& p, MaxTouchController& chip) {
    t.count        = std::min<uint16_t>(static_cast<uint16_t>(t.count + 1u), ReleaseCycles(chip));
    t.raw_x        = p.x;
    t.raw_y        = p.y;
    const int hyst = chip.T9Field(t.moved != 0u ? kMxtT9MovHystNOff : kMxtT9MovHystIOff);
    if (std::abs(p.x - t.report_x) <= hyst && std::abs(p.y - t.report_y) <= hyst) return;
    t.moved            = 1u;
    t.report_x         = p.x;
    t.report_y         = p.y;
    const uint8_t ctrl = chip.T9Field(kMxtT9CtrlOff);
    if ((ctrl & kMxtCtrlRpten) != 0u && (ctrl & kDisMove) == 0u) Report(chip, slot, kMxtT9Detect | kMove, p);
}

void MaxTouchTouchscreen::Release(Touch& t, uint8_t slot, MaxTouchController& chip) {
    const bool     raw  = (chip.T9Field(kMxtT9YEdgeCtrlOff) & kRelUpdate) != 0u;
    const Position at   = raw ? Position{t.raw_x, t.raw_y} : Position{t.report_x, t.report_y};
    const uint8_t  ctrl = chip.T9Field(kMxtT9CtrlOff);
    t                   = Touch{};
    if ((ctrl & kMxtCtrlRpten) != 0u && (ctrl & kDisRel) == 0u) Report(chip, slot, kRelease, at);
    if (Busy()) return;
    const uint8_t timeout = chip.T7Field(kMxtT7ActvToIdleOff);
    int64_t       hold    = timeout * kActiveToIdleStep;
    if (timeout == 0u) {
        const uint8_t active = chip.T7Field(kMxtT7ActvAcqIntOff);
        hold = active == kFreeRun ? FreeRunNs(chip) : active * kNsPerMs;
    }
    active_until_ns_ = emu_.Get<GuestCycleClock>().NowNs() + hold;
}

void MaxTouchTouchscreen::Report(MaxTouchController& chip, uint8_t slot, uint8_t status, Position at) const {
    const uint16_t t9      = chip.Start(kMxtT9);
    const uint16_t x_range = chip.ConfigRange(t9 + kMxtT9XRangeOff);
    const uint16_t y_range = chip.ConfigRange(t9 + kMxtT9YRangeOff);
    const uint8_t  orient  = chip.T9Field(kMxtT9OrientOff);
    bool           x_12bit = MxtRange12Bit(x_range);
    bool           y_12bit = MxtRange12Bit(y_range);
    if ((orient & kInvertX) != 0u) at.x = static_cast<uint16_t>(x_range - at.x);
    if ((orient & kInvertY) != 0u) at.y = static_cast<uint16_t>(y_range - at.y);
    if ((orient & kSwitch) != 0u) {
        std::swap(at.x, at.y);
        std::swap(x_12bit, y_12bit);
    }
    const uint8_t x_msb = static_cast<uint8_t>(x_12bit ? at.x >> 4u : at.x >> 2u);
    const uint8_t y_msb = static_cast<uint8_t>(y_12bit ? at.y >> 4u : at.y >> 2u);
    const uint8_t x_lsb = static_cast<uint8_t>(x_12bit ? (at.x & 0xFu) << 4u : (at.x & 0x3u) << 6u);
    const uint8_t y_lsb = static_cast<uint8_t>(y_12bit ? at.y & 0xFu : (at.y & 0x3u) << 2u);
    chip.PostTouch(slot, {status, x_msb, y_msb, static_cast<uint8_t>(x_lsb | y_lsb), kMxtContactArea, 0u, 0u});
}

void MaxTouchTouchscreen::Acquire() {
    armed_     = false;
    auto& chip = emu_.Get<MaxTouchController>();
    if (!chip.TouchscreenScanning()) {
        touches_.fill(Touch{});
        for (ContactInput& c : contacts_) c.slot = -1;
        return;
    }
    if (IntervalNs(chip) == 0) return;
    std::array<Position, kContacts> at{};
    for (uint8_t c = 0u; c < kContacts; ++c) {
        ContactInput& in = contacts_[c];
        if (in.down) at[c] = Locate(chip, c);
        if (in.slot < 0) continue;
        Touch& t = touches_[in.slot];
        if (!in.down || Jumped(t, at[c], chip)) {
            if (t.state == TouchState::kDetecting) t = Touch{};
            in.slot = -1;
        }
    }
    for (uint8_t c = 0u; c < kContacts; ++c) {
        ContactInput& in = contacts_[c];
        if (!in.down || in.slot >= 0) continue;
        const int continued = Continued(at[c], chip);
        const int slot      = continued >= 0 ? continued : FreeSlot(chip);
        if (slot < 0) continue;
        in.slot = static_cast<int8_t>(slot);
        if (continued < 0) {
            Touch& t = touches_[slot];
            t        = Touch{};
            t.state  = TouchState::kDetecting;
        }
    }
    for (uint8_t slot = 0u; slot < touches_.size(); ++slot) {
        Touch&    t     = touches_[slot];
        const int owner = Owner(slot);
        if (t.state == TouchState::kDetecting) {
            const Position& p = at[owner];
            t.raw_x           = p.x;
            t.raw_y           = p.y;
            if (++t.count >= DetectCycles(chip, slot)) Detect(t, slot, p, chip);
        } else if (t.state == TouchState::kDetected) {
            if (owner >= 0) {
                Follow(t, slot, at[owner], chip);
            } else if (--t.count == 0u) {
                Release(t, slot, chip);
            }
        }
    }
    Schedule();
}

void MaxTouchTouchscreen::SaveState(StateWriter& w) {
    static_assert(StateVisitCoversAllBytes<Touch>([](Touch& t, StateFieldBytes& f) { Touch::Visit(t, f); }),
                  "Touch::Visit must name every field of a touch");
    const int64_t now = emu_.Get<GuestCycleClock>().NowNs();
    w.Write<uint8_t>("mxt_touch_armed", armed_ ? 1u : 0u);
    w.Write<int64_t>("mxt_touch_left_ns", due_ns_ - now);
    w.Write<int64_t>("mxt_touch_active_left_ns", std::max<int64_t>(active_until_ns_ - now, 0));
    for (const ContactInput& c : contacts_) w.Write<int8_t>("mxt_touch_contact_slot", c.slot);
    StateWriteField field(w);
    for (Touch& t : touches_) Touch::Visit(t, field);
}

void MaxTouchTouchscreen::RestoreState(StateReader& r) {
    uint8_t       armed     = 0u;
    int64_t       left_ns   = 0;
    int64_t       active_ns = 0;
    const int64_t now       = emu_.Get<GuestCycleClock>().NowNs();
    r.Read("mxt_touch_armed", armed);
    r.Read("mxt_touch_left_ns", left_ns);
    r.Read("mxt_touch_active_left_ns", active_ns);
    for (ContactInput& c : contacts_) r.Read("mxt_touch_contact_slot", c.slot);
    StateReadField field(r);
    for (Touch& t : touches_) Touch::Visit(t, field);
    armed_           = armed != 0u;
    due_ns_          = now + left_ns;
    active_until_ns_ = now + active_ns;
    for (ContactInput& c : contacts_) c.down = false;
}

void MaxTouchTouchscreen::PostRestore() {
    if (armed_) Arm(due_ns_);
}

REGISTER_SERVICE(MaxTouchTouchscreen);

}
