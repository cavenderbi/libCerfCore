#pragma once

#include <cerfcore/core/callback_list.h>
#include <cerfcore/core/service.h>
#include "../../execution/guest_cycle_clock.h"

#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329Radio : public Service {
public:
    using Service::Service;

    static constexpr int32_t kBcmeNotUp = -4;

    bool ShouldRegister() override;
    void OnReady() override;

    void Reset();
    void Stop();

    void     Up();
    uint32_t Disabled() const;
    int32_t  Disassociate() const;
    bool     Monitor() const;
    void     SetMonitor(bool monitor);
    bool     Mpc() const;
    void     SetMpc(bool mpc);
    void     Hold();
    void     Release();
    bool     IsUp() const;
    void     SetAssociated(bool associated);
    void     AddWatchdogListener(CallbackList<>::Callback listener);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void Watchdog();
    void MpcUpdate(bool held);
    bool MpcAllowed(bool held) const;
    void ArmWatchdog();

    GuestCycleClock*        clock_            = nullptr;
    GuestCycleClock::Event* watchdog_         = nullptr;
    CallbackList<>          watchdog_listeners_;
    int64_t                 next_tick_ns_     = 0;
    int64_t                 restored_left_ns_ = 0;
    uint32_t                disabled_         = 0u;
    uint8_t                 mpc_delay_        = 0u;
    uint8_t                 mpc_delay_count_  = 0u;
    bool                    up_               = false;
    bool                    mpc_              = true;
    bool                    monitor_          = false;
    bool                    associated_       = false;
};

}
