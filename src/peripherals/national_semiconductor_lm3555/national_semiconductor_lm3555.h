#pragma once

#include "../../execution/guest_cycle_clock.h"
#include "../../socs/i2c_register_pointer.h"
#include "../../socs/i2c_slave.h"
#include <cerfcore/host/machine_indicators.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace cerfcore {

class NationalSemiconductorLm3555 : public I2cSlave, public MachineLamp {
public:
    using I2cSlave::I2cSlave;

    bool ShouldRegister() override;
    void OnReady() override;

    bool    MatchesAddress(uint8_t slave_addr) const override;
    void    TxnStart(uint8_t slave_addr) override;
    bool    TxnWriteByte(uint8_t slave_addr, uint8_t byte) override;
    uint8_t TxnReadByte(uint8_t slave_addr) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;
    void PostRestore() override;

    void InputsChanged();

    std::string ObjectId() const override { return "camera_flash"; }
    static constexpr char kObjectName[] = "Camera flash";
    std::string ObjectName() const override { return kObjectName; }
    LampState   Lamp() const override;

private:
    enum class Output : uint8_t { kStandby, kTorch, kAssist, kFlash, kIndicator };

    static bool DrivesLeds(Output output);

    uint8_t ReadRegister(uint8_t reg);
    void    WriteRegister(uint8_t reg, uint8_t value);
    Output  Next();
    Output  StrobeFlash(bool strobe, bool rising);
    Output  OutputDisabled(bool torch) const;
    void    Apply(Output next);
    void    DetectDiodes();
    void    ArmFlashEnd();
    void    FlashTimeout();

    GuestCycleClock*        clock_       = nullptr;
    GuestCycleClock::Event* flash_event_ = nullptr;
    I2cRegisterPointer      pointer_;
    std::atomic<Output>     output_{Output::kStandby};
    int64_t                 flash_end_ns_    = 0;
    uint8_t                 indicator_timer_ = 0u;
    uint8_t                 current_set_     = 0u;
    uint8_t                 control_         = 0u;
    uint8_t                 faults_          = 0u;
    bool                    two_leds_        = false;
    bool                    strobe_level_    = false;
    bool                    fault_lock_      = false;
};

}
