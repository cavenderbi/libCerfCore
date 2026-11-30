#pragma once

#include <cerfcore/core/service.h>
#include "../../lcd/display_size_latch.h"

#include <atomic>
#include <cstdint>

namespace cerfcore {

class NokiaSeaRayPanelTe;
class StateReader;
class StateWriter;

inline constexpr uint16_t kNokiaSeaRayPanelWidth  = 480u;
inline constexpr uint16_t kNokiaSeaRayPanelHeight = 864u;

struct NokiaSeaRayPanelWindow {
    bool     shows      = false;
    bool     partial    = false;
    uint32_t first_line = 0u;
    uint32_t last_line  = 0u;
};

class NokiaSeaRayPanelDcs : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void     Execute(uint32_t command, const uint8_t* parameters, uint32_t count);
    uint32_t ReadResponse(uint32_t command) const;

    NokiaSeaRayPanelWindow Window() const;

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void     PowerOnReset();
    void     ResetPanelState();
    void     SetResetLine(bool asserted);
    void     RequireReleased(uint32_t command) const;
    void     RequireParameters(uint32_t command, uint32_t have, uint32_t want);
    void     SetPartialRows(uint32_t first_line, uint32_t last_line);
    uint32_t PowerMode() const;

    bool Has(uint32_t flag) const;
    void Set(uint32_t flag, bool on);
    void Store(uint32_t flags, uint32_t first_line, uint32_t last_line);

    NokiaSeaRayPanelTe* te_ = nullptr;
    DisplaySizeLatch    size_latch_;

    uint32_t brightness_      = 0u;
    uint32_t control_display_ = 0u;
    uint32_t power_save_      = 0u;
    bool     reset_held_      = false;

    std::atomic<uint32_t> state_{0u};
};

}
