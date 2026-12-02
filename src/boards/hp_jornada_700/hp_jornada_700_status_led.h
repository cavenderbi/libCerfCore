#pragma once

#include <cerfcore/core/service.h>
#include <cerfcore/host/machine_indicators.h>

#include <mutex>
#include <string>

namespace cerfcore {

class StateReader;
class StateWriter;

class HpJornada700StatusLed : public Service, public MachineLamp {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void SetRed(bool on);
    void SetGreenFlashing(bool on);

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

    std::string ObjectId() const override { return "status_led"; }
    static constexpr char kObjectName[] = "Status LED";
    std::string ObjectName() const override { return kObjectName; }
    LampState   Lamp() const override;

private:
    class GreenElement final : public MachineLamp {
    public:
        explicit GreenElement(const HpJornada700StatusLed& owner) : owner_(owner) {}
        std::string ObjectId() const override { return "green_element"; }
        static constexpr char kObjectName[] = "Status LED green element";
        std::string ObjectName() const override { return kObjectName; }
        LampState   Lamp() const override;

        using MachineLamp::Refresh;

    private:
        const HpJornada700StatusLed& owner_;
    };

    bool RedOn() const;
    bool GreenFlashing() const;
    void RefreshBoth();

    mutable std::mutex mtx_;
    bool               red_on_         = false;
    bool               green_flashing_ = false;
    GreenElement       green_{*this};
};

}
