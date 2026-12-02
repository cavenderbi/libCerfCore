#pragma once

#include <cerfcore/host/touch_input.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace cerfengine { class HostRequestChannel; }

namespace cerfcore {

class CerfEmulator;

class HostPenInput {
public:
    struct Pen {
        uint8_t kind    = 0u;
        int     x       = 0;
        int     y       = 0;
        uint8_t contact = 0u;
    };
    struct Point {
        int x;
        int y;
    };
    struct PanelRange {
        uint16_t x_lo;
        uint16_t x_hi;
        uint16_t y_lo;
        uint16_t y_hi;
    };
    static constexpr uint8_t kPenUp       = 0u;
    static constexpr uint8_t kPenDown     = 1u;
    static constexpr uint8_t kZoneUp      = 2u;
    static constexpr uint8_t kZoneDown    = 3u;
    static constexpr uint8_t kContactUp   = 4u;
    static constexpr uint8_t kContactDown = 5u;

    static Pen ZoneEdge(bool down, int x, int y);

    void Attach(CerfEmulator& emu, std::function<void(const Pen&)> apply);
    void ApplyInPark();
    void Queue(const Pen& pen);
    void QueueEdge(bool down, int x, int y);
    void Down(int x, int y);
    void Up();
    void Track(int x, int y);
    Point Latest() const;
    void ContactDown(uint8_t contact, int x, int y);
    void ContactUp(uint8_t contact);
    void TrackContact(uint8_t contact, int x, int y);
    Point ContactLatest(uint8_t contact) const;
    void MapToPanel(int x, int y, const PanelRange& range, uint16_t* adc_x, uint16_t* adc_y) const;
    void Apply();
    void Clear();

private:
    CerfEmulator*                    emu_ = nullptr;
    std::function<void(const Pen&)>  apply_;
    std::mutex                       mtx_;
    std::vector<Pen>                 pens_;
    std::array<std::atomic<uint64_t>, TouchContacts::kMaxContacts> latest_{};
    cerfengine::HostRequestChannel*  requests_ = nullptr;
};

}
