#pragma once

#include <cerfcore/core/service.h>

#include <atomic>

namespace cerfcore {

class CasioCassiopeiaA10NmiLine;
class Hd6417096OnKeyInput;

class CasioCassiopeiaA10OnKey : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void SetHeld(bool down);
    void SetHeldFromHost(bool down);

private:
    void Hold(bool cpu_running);
    void Release();

    Hd6417096OnKeyInput*       on_key_input_ = nullptr;
    CasioCassiopeiaA10NmiLine* nmi_line_     = nullptr;
    std::atomic<bool>          standby_{false};
};

}
