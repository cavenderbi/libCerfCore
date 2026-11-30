#pragma once

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>

namespace cerfcore {

class StateWriter;
class StateReader;

class Pm8058Lpg : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    static constexpr uint16_t kRegCtlBase = 0x013Cu;
    static constexpr uint16_t kCtlRegs    = 7u;
    static constexpr uint16_t kRegBankSel = 0x0143u;
    static constexpr uint16_t kRegBankEn  = 0x0144u;
    static constexpr uint32_t kBanks      = 8u;

    static bool Owns(uint16_t reg) { return reg >= kRegCtlBase && reg <= kRegBankEn; }

    uint8_t BankEnable() const { return bank_en_; }
    void    WriteReg(uint16_t reg, uint8_t value);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void Reset();

    std::array<std::array<uint8_t, kCtlRegs>, kBanks> ctl_{};
    uint8_t bank_sel_ = 0u;
    uint8_t bank_en_  = 0u;
};

}
