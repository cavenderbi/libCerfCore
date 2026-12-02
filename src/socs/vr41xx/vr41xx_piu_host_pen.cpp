#include "vr41xx_piu_host_pen.h"

#include <cerfcore/core/cerf_emulator.h>
#include "../../execution/engine_bridge.h"
#include <cerfengine/host_request_channel.h>

namespace cerfcore {

namespace {

constexpr uint16_t kAdcMask = 0x3FFu;

PenZoneContact::Point Masked(uint16_t x, uint16_t y) {
    return PenZoneContact::Point{static_cast<uint16_t>(x & kAdcMask), static_cast<uint16_t>(y & kAdcMask)};
}

}

void Vr41xxPiuHostPen::Attach(std::function<void()> apply) {
    requests_ = &emu_.Get<EngineBridge>().Engine().Get<cerfengine::HostRequestChannel>();
    requests_->RegisterListener(std::move(apply));
}

void Vr41xxPiuHostPen::Host(bool down, uint16_t x, uint16_t y) {
    std::unique_lock<std::mutex> lk(mtx_);
    host_ = Masked(x, y);
    contact_.Host(down);
    Changed(lk);
}

void Vr41xxPiuHostPen::Zone(bool down, uint16_t x, uint16_t y) {
    std::unique_lock<std::mutex> lk(mtx_);
    contact_.Zone(down, Masked(x, y));
    Changed(lk);
}

void Vr41xxPiuHostPen::Changed(std::unique_lock<std::mutex>& lk) {
    changed_ = true;
    lk.unlock();
    requests_->Request();
}

std::optional<Vr41xxPiuPenPoint> Vr41xxPiuHostPen::TakePen() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!changed_) return std::nullopt;
    changed_                       = false;
    const PenZoneContact::Point at = contact_.ZoneGivesPosition() ? contact_.ZonePoint() : host_;
    return Vr41xxPiuPenPoint{contact_.Down(), at.x, at.y};
}

void Vr41xxPiuHostPen::Clear() {
    std::lock_guard<std::mutex> lk(mtx_);
    host_ = PenZoneContact::Point{};
    contact_.Clear();
    changed_ = false;
}

}
