#include "hp_jornada_700_status_led.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include <cerfcore/host/machine_object_tree.h>
#include <cerfcore/state/state_stream.h>
#include "hp_jornada_700_family_id.h"

namespace cerfcore {

REGISTER_SERVICE(HpJornada700StatusLed);

namespace {
constexpr uint32_t  kFlashHalfMs = 500;
constexpr ObjectRgb kRedColor{255, 40, 40};
constexpr ObjectRgb kGreenColor{80, 255, 80};
}

bool HpJornada700StatusLed::ShouldRegister() {
    return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::HpJornada700;
}

void HpJornada700StatusLed::OnReady() {
    auto& tree = emu_.Get<MachineObjectTree>();
    tree.Add(this);
    tree.Add(&green_, this);
}

void HpJornada700StatusLed::SetRed(bool on) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        red_on_ = on;
    }
    LOG(Periph, "[J720LED] status LED red %s\n", on ? "on" : "off");
    Refresh();
}

void HpJornada700StatusLed::SetGreenFlashing(bool on) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        green_flashing_ = on;
    }
    LOG(Periph, "[J720LED] status LED green %s\n", on ? "flashing" : "off");
    green_.Refresh();
}

bool HpJornada700StatusLed::RedOn() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return red_on_;
}

bool HpJornada700StatusLed::GreenFlashing() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return green_flashing_;
}

void HpJornada700StatusLed::RefreshBoth() {
    Refresh();
    green_.Refresh();
}

LampState HpJornada700StatusLed::Lamp() const { return LampState{RedOn(), false, kRedColor}; }

LampState HpJornada700StatusLed::GreenElement::Lamp() const {
    const bool flashing = owner_.GreenFlashing();
    return LampState{flashing, flashing, kGreenColor, flashing ? kFlashHalfMs : 0u, flashing ? kFlashHalfMs : 0u};
}

void HpJornada700StatusLed::SaveState(StateWriter& w) const {
    std::lock_guard<std::mutex> lk(mtx_);
    w.Write<uint8_t>("status_led_red", red_on_ ? 1u : 0u);
    w.Write<uint8_t>("status_led_green_flashing", green_flashing_ ? 1u : 0u);
}

void HpJornada700StatusLed::RestoreState(StateReader& r) {
    uint8_t red   = 0;
    uint8_t green = 0;
    r.Read("status_led_red", red);
    r.Read("status_led_green_flashing", green);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        red_on_         = red != 0u;
        green_flashing_ = green != 0u;
    }
    RefreshBoth();
}

}
