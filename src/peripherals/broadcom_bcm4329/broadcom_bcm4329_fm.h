#pragma once

#include <cerfcore/core/service.h>
#include <cerfcore/state/state_stream.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace cerfcore {

class BroadcomBcm4329Fm : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Reset();
    bool Execute(uint16_t opcode, const uint8_t* params, size_t n, std::vector<uint8_t>& ret, bool& interrupt);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    static constexpr size_t kCoreRegisters    = 0x2Au;
    static constexpr size_t kWideRegisterSize = 8u;
    static constexpr size_t kWideRegisters    = 8u;

    void Write(uint8_t reg, const uint8_t* data, size_t n, bool& interrupt);
    void Read(uint8_t reg, size_t n, std::vector<uint8_t>& ret);
    void WriteCore(uint8_t reg, uint8_t value, bool& interrupt);
    uint8_t ReadCore(uint8_t reg);
    size_t WideIndex(uint8_t reg) const;
    uint16_t SearchOutcome();
    void Raise(uint16_t flags, bool& interrupt);

    std::mutex                                     mu_;
    std::array<uint8_t, kCoreRegisters>            core_{};
    uint16_t                                       flags_ = 0u;
    std::array<std::array<uint8_t, kWideRegisterSize>, kWideRegisters> wide_{};
};

}
