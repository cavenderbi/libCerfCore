#pragma once

#include <atomic>
#include <cstdint>
#include <functional>

namespace cerfcore {

class CasioKeyWord;
class StateWriter;
class StateReader;

class CasioJx670Keys {
public:
    void Init(CasioKeyWord& word, std::function<void()> on_status_change);
    void PowerOnRegisters();

    bool TryReadHalf (uint32_t off, uint16_t& out) const;
    bool TryWriteHalf(uint32_t off, uint16_t  value);

    void LatchWake(uint16_t bits);
    bool IrqPending() const;

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    uint16_t ArmedMask() const;

    const CasioKeyWord*   word_ = nullptr;
    std::function<void()> on_status_change_;

    std::atomic<uint16_t> enable_{0};
    std::atomic<uint16_t> latch_{0};
    std::atomic<uint16_t> cfg_[16] = {};
};

}
