#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <mutex>

namespace cerfcore {

class StateReader;
class StateWriter;
class Vr41xxGiu;

class CasioPocketpostpetSideButtons : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void SetButton(uint16_t mask, bool pressed);

    uint16_t Status();
    uint16_t Mask();
    uint16_t Pending();
    void     WriteMask(uint16_t value);
    void     ClearPending(uint16_t value);

    void PowerOn();
    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);
    void PostRestore();

private:
    static constexpr uint16_t kInterruptLines = 0xE2u;
    static constexpr int      kGiuPin         = 9;

    void PublishLocked(bool force);

    Vr41xxGiu* giu_ = nullptr;
    std::mutex mtx_;
    uint16_t   status_   = 0;
    uint16_t   mask_     = 0;
    uint16_t   pending_  = 0;
    bool       asserted_ = false;
};

}
