#pragma once

#include <cerfcore/core/service.h>
#include <cerfcore/state/state_stream.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace cerfcore {

inline constexpr uint32_t kMsm8255VfeFramedropUnits = 4u;

class Msm8255VfeBus : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Reset() {
        ping_pong_ = 0u;
        ResetFramedrop();
    }
    void ResetFramedrop();
    void     Reload(uint32_t masters);
    uint32_t PingPongStatus() const { return ping_pong_; }
    uint32_t CompleteFrame(std::span<const uint32_t> config);

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    uint32_t FramedropUnit(std::span<const uint32_t> config, uint32_t master) const;
    bool     AdvanceFramedrop(std::span<const uint32_t> config, uint32_t unit);
    void     WriteBlankPlane(uint32_t address, uint32_t image_size, uint32_t buffer_cfg);
    void     WriteBlankStats(uint32_t module, uint32_t address);

    uint32_t                                         ping_pong_ = 0u;
    std::array<uint32_t, kMsm8255VfeFramedropUnits> framedrop_position_{};
    std::vector<uint8_t>                             line_;
};

}
