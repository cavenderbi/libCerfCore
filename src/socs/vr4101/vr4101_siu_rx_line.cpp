#include "vr4101_siu_rx_line.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/state/state_stream.h>
#include "vr4101_id.h"

#include <utility>

namespace cerfcore {

bool Vr4101SiuRxLine::ShouldRegister() { return emu_.Get<BoardContext>().GetSocId() == SocId::Vr4101; }

void Vr4101SiuRxLine::OnReady() {
    rx_.Attach([this] { Settle(); }, [this] { OnHostRequest(); }, [this] { OnRate(); });
}

void Vr4101SiuRxLine::Attach(LandFn land, IdleFn on_idle) {
    land_    = std::move(land);
    on_idle_ = std::move(on_idle);
}

bool Vr4101SiuRxLine::Idle() const {
    std::lock_guard<std::mutex> lk(mu_);
    return rx_.Line().Idle();
}

void Vr4101SiuRxLine::SetTiming(const Timing& timing) {
    std::vector<uint8_t> landed;
    bool                 idle = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (timing == rx_.Current()) return;
        idle = rx_.SetTiming(timing, [&landed](uint16_t entry) { landed.push_back(static_cast<uint8_t>(entry)); });
    }
    Finish(landed, idle);
}

void Vr4101SiuRxLine::Settle() {
    std::vector<uint8_t> landed;
    bool                 idle = false;
    Land(landed, idle);
    Finish(landed, idle);
}

void Vr4101SiuRxLine::Reset() {
    bool dropped = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        dropped = rx_.Stop();
    }
    if (dropped) on_idle_();
}

void Vr4101SiuRxLine::Save(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mu_);
    rx_.Save(w);
}

void Vr4101SiuRxLine::Restore(StateReader& r) {
    std::lock_guard<std::mutex> lk(mu_);
    rx_.Restore(r);
    rx_.Arm();
}

void Vr4101SiuRxLine::OnHostRequest() {
    bool idle = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        idle = rx_.Intake();
    }
    if (idle) on_idle_();
}

void Vr4101SiuRxLine::OnRate() {
    std::lock_guard<std::mutex> lk(mu_);
    rx_.Rescale();
}

void Vr4101SiuRxLine::Land(std::vector<uint8_t>& landed, bool& idle) {
    std::lock_guard<std::mutex> lk(mu_);
    idle = rx_.Settle([&landed](uint16_t entry) { landed.push_back(static_cast<uint8_t>(entry)); });
}

void Vr4101SiuRxLine::Finish(const std::vector<uint8_t>& landed, bool idle) {
    for (const uint8_t byte : landed) land_(byte);
    if (idle) on_idle_();
}

REGISTER_SERVICE(Vr4101SiuRxLine);

}
