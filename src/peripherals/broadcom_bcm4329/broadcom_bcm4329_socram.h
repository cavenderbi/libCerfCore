#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329Socram : public Service {
public:
    using Service::Service;

    static constexpr uint32_t kMemorySize = 0x48000u;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t Read(uint32_t offset) const;
    void Write(uint32_t offset, uint32_t value);

    uint32_t ReadMemory32(uint32_t addr) const;
    std::vector<uint8_t> ReadMemory(uint32_t addr, uint32_t bytes) const;
    void WriteMemory32(uint32_t addr, uint32_t value);
    void WriteMemory(uint32_t addr, const uint8_t* data, uint32_t bytes);

    void ClearMemory();
    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    [[noreturn]] void Unmodeled(const char* what, uint32_t offset, uint32_t value) const;

    std::vector<uint8_t> memory_;
};

}
