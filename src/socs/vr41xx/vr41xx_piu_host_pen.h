#pragma once

#include "../../peripherals/touch/pen_zone_contact.h"

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>

namespace cerfengine { class HostRequestChannel; }

namespace cerfcore {

class CerfEmulator;

struct Vr41xxPiuPenPoint {
    bool     down = false;
    uint16_t x    = 0;
    uint16_t y    = 0;
};

class Vr41xxPiuHostPen {
public:
    explicit Vr41xxPiuHostPen(CerfEmulator& emu) : emu_(emu) {}

    void Attach(std::function<void()> apply);

    void Host(bool down, uint16_t x, uint16_t y);
    void Zone(bool down, uint16_t x, uint16_t y);

    std::optional<Vr41xxPiuPenPoint> TakePen();

    void Clear();

private:
    void Changed(std::unique_lock<std::mutex>& lk);

    CerfEmulator&                   emu_;
    cerfengine::HostRequestChannel* requests_ = nullptr;
    std::mutex                      mtx_;
    PenZoneContact::Point           host_;
    PenZoneContact                  contact_;
    bool                            changed_ = false;
};

}
