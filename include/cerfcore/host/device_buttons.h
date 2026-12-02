#pragma once

#include "../core/service.h"
#include "machine_indicators.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cerfcore {

class CerfEmulator;

struct DeviceTouchZone {
    const char* id;
    const char* name;
    uint16_t    x;
    uint16_t    y;
};

class DeviceButtons : public Service {
public:
    using Service::Service;
    ~DeviceButtons() override = default;

    void OnReady() override;

protected:
    using ZoneEdge = std::function<void(uint16_t, uint16_t)>;

    struct ButtonSpec {
        std::string           id;
        std::string           name;
        std::function<void()> press;
        std::function<void()> release;
        bool                  pointer = false;
    };

    virtual std::vector<ButtonSpec> BoardButtons() = 0;

    std::vector<ButtonSpec> TouchZoneButtons(std::span<const DeviceTouchZone> zones, ZoneEdge press,
                                             ZoneEdge release) const;

private:
    class WiredButton final : public MachineButton {
    public:
        WiredButton(CerfEmulator& emu, ButtonSpec spec) : MachineButton(emu), spec_(std::move(spec)) {}
        std::string ObjectId() const override { return spec_.id; }
        std::string ObjectName() const override { return spec_.name; }

        void Lift();
        void Forget() { engaged_.store(false, std::memory_order_release); }

    private:
        bool Pressed() override;
        void Released() override;

        ButtonSpec        spec_;
        std::atomic<bool> engaged_{false};
    };

    std::vector<std::unique_ptr<WiredButton>> buttons_;
};

}
