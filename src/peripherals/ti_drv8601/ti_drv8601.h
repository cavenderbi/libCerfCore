#pragma once

#include <cerfcore/core/service.h>
#include <cerfcore/host/machine_indicators.h>

#include <atomic>
#include <string>

namespace cerfcore {

class TiDrv8601 : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void InputsChanged();

private:
    class Motor final : public MachineVibrator {
    public:
        Motor(TiDrv8601& owner, CerfEmulator& emu) : MachineVibrator(emu), owner_(owner) {}

        std::string ObjectId() const override { return "vibrator"; }
        static constexpr char kObjectName[] = "Vibrator";
        std::string ObjectName() const override { return kObjectName; }
        bool        Vibrating() const override { return owner_.driving_.load(std::memory_order_acquire); }

        using MachineVibrator::Refresh;

    private:
        TiDrv8601& owner_;
    };

    std::atomic<bool> driving_{false};
    Motor             motor_{*this, emu_};
};

}
