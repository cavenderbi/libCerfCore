#pragma once

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329Backplane : public Service {
public:
    using Service::Service;

    static constexpr uint32_t kCoreCount = 9u;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t Read32(uint32_t addr);
    void ReadMemoryBytes(uint32_t addr, uint8_t* out, uint32_t bytes);
    void WriteMemoryBytes(uint32_t addr, const uint8_t* data, uint32_t bytes);
    void Write32(uint32_t addr, uint32_t value);

    void PowerOnReset();
    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    uint32_t CoreIndex(uint32_t addr) const;
    void RequireRunning(uint32_t core, uint32_t addr) const;
    void RequireMemoryRange(uint32_t addr, uint32_t bytes);
    uint32_t ReadAgent(uint32_t core, uint32_t offset) const;
    void WriteAgent(uint32_t core, uint32_t offset, uint32_t value);
    void WriteStateLow(uint32_t core, uint32_t value);

    [[noreturn]] void Unmodeled(const char* what, uint32_t addr, uint32_t value) const;

    std::array<uint32_t, kCoreCount> state_low_{};
    std::array<uint32_t, kCoreCount> initiator_state_{};
};

}
