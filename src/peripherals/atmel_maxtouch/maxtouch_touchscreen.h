#pragma once

#include "../../execution/guest_cycle_clock.h"
#include "../touch/host_pen_target.h"
#include "maxtouch_layout.h"

#include <cerfcore/core/service.h>
#include <cerfcore/state/state_stream.h>

#include <array>
#include <cstdint>

namespace cerfcore {

class MaxTouchController;

class MaxTouchTouchscreen : public Service, public HostPenTarget {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void ApplyPen(const HostPenInput::Pen& pen) override;
    void ResetPen() override;
    bool TakesContacts() const override { return true; }

    void PressTouchSpace(uint16_t x, uint16_t y);
    void ReleaseTouchSpace();

    void ResetTouch();
    void ConfigChanged();
    void ReportAll();
    bool Sleeping();

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);
    void PostRestore();

private:
    enum class TouchState : uint8_t { kFree, kDetecting, kDetected };

    enum Contact : uint8_t {
        kHostContact  = 0u,
        kSpaceContact = TouchContacts::kMaxContacts,
        kContacts     = kSpaceContact + 1u,
    };

    struct ContactInput {
        bool     down    = false;
        int8_t   slot    = -1;
        uint32_t plate_x = 0u;
        uint32_t plate_y = 0u;
    };

    struct Position {
        uint16_t x = 0u;
        uint16_t y = 0u;
    };

    struct Touch {
        uint16_t   count    = 0u;
        TouchState state    = TouchState::kFree;
        uint8_t    moved    = 0u;
        uint16_t   raw_x    = 0u;
        uint16_t   raw_y    = 0u;
        uint16_t   report_x = 0u;
        uint16_t   report_y = 0u;

        template <typename F>
        static constexpr void Visit(Touch& t, F& field) {
            field("mxt_touch_count", t.count);
            field("mxt_touch_state", t.state);
            field("mxt_touch_moved", t.moved);
            field("mxt_touch_raw_x", t.raw_x);
            field("mxt_touch_raw_y", t.raw_y);
            field("mxt_touch_report_x", t.report_x);
            field("mxt_touch_report_y", t.report_y);
        }
    };

    void     Acquire();
    bool     Down() const;
    uint8_t  DownContacts() const;
    uint8_t  TrackedTouches() const;
    int      Owner(uint8_t slot) const;
    int64_t  FreeRunNs(const MaxTouchController& chip) const;
    void     Schedule();
    void     Arm(int64_t due_ns);
    bool     Busy() const;
    bool     FastDetectIntegration(const MaxTouchController& chip) const;
    bool     ActiveMode();
    int64_t  IntervalNs(const MaxTouchController& chip);
    Position Locate(const MaxTouchController& chip, uint8_t contact) const;
    bool     Jumped(const Touch& t, const Position& p, const MaxTouchController& chip) const;
    int      Continued(const Position& p, const MaxTouchController& chip) const;
    int      FreeSlot(const MaxTouchController& chip) const;
    void     Detect(Touch& t, uint8_t slot, const Position& p, MaxTouchController& chip);
    void     Follow(Touch& t, uint8_t slot, const Position& p, MaxTouchController& chip);
    void     Release(Touch& t, uint8_t slot, MaxTouchController& chip);
    void     Report(MaxTouchController& chip, uint8_t slot, uint8_t status, Position at) const;
    uint8_t  NextTchdi(const MaxTouchController& chip) const;
    uint16_t ReleaseCycles(const MaxTouchController& chip) const;
    uint16_t DetectCycles(const MaxTouchController& chip, uint8_t slot) const;

    std::array<Touch, kMxtT9Touches>        touches_{};
    std::array<ContactInput, kContacts>     contacts_{};
    GuestCycleClock::Event*                 event_           = nullptr;
    int64_t                                 due_ns_          = 0;
    int64_t                                 active_until_ns_ = 0;
    bool                                    armed_           = false;
};

}
