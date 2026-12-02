#include <cerfcore/host/device_buttons.h>

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/host/host_pointer_input_lock.h>
#include <cerfcore/host/machine_object_tree.h>
#include <cerfcore/state/hibernation.h>

#include <utility>

namespace cerfcore {

bool DeviceButtons::WiredButton::Pressed() {
    if (!spec_.pointer) {
        spec_.press();
        return true;
    }
    return emu_.Get<HostPointerInputLock>().AdmitUnlessHeld([this] {
        spec_.press();
        engaged_.store(true, std::memory_order_release);
    });
}

void DeviceButtons::WiredButton::Released() {
    if (!spec_.pointer) {
        spec_.release();
        return;
    }
    Lift();
}

void DeviceButtons::WiredButton::Lift() {
    if (engaged_.exchange(false, std::memory_order_acq_rel)) spec_.release();
}

void DeviceButtons::OnReady() {
    auto& tree = emu_.Get<MachineObjectTree>();
    for (ButtonSpec& spec : BoardButtons()) {
        buttons_.push_back(std::make_unique<WiredButton>(emu_, std::move(spec)));
        tree.Add(buttons_.back().get());
    }
    emu_.Get<HostPointerInputLock>().RegisterAcquireListener([this] {
        for (auto& button : buttons_) button->Lift();
    });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] {
        for (auto& button : buttons_) button->Forget();
    });
}

std::vector<DeviceButtons::ButtonSpec> DeviceButtons::TouchZoneButtons(std::span<const DeviceTouchZone> zones,
                                                                       ZoneEdge press, ZoneEdge release) const {
    std::vector<ButtonSpec> out;
    for (const DeviceTouchZone& z : zones) {
        out.push_back(ButtonSpec{z.id, z.name, [press, x = z.x, y = z.y] { press(x, y); },
                                 [release, x = z.x, y = z.y] { release(x, y); }, true});
    }
    return out;
}

}
