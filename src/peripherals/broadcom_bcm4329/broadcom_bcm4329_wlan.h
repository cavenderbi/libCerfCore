#pragma once

#include "../mmc/sdio_card_base.h"

#include <array>
#include <cstdint>
#include <vector>

namespace cerfcore {

class BroadcomBcm4329Wlan : public SdioCardBase {
public:
    using SdioCardBase::SdioCardBase;

    static constexpr uint32_t kEnableInputCount = 2u;
    static constexpr uint32_t kSupplyCount      = 1u;

    bool ShouldRegister() override;
    void OnReady() override;

    void SetEnableInput(uint32_t index, bool high);
    void SetSupply(uint32_t index, bool on);

    void InterruptSourceChanged();

protected:
    uint32_t SlotIndex() const override;
    uint32_t FunctionCount() const override;
    uint8_t CccrRevision() const override;
    bool SupportsHighSpeed() const override;
    uint32_t OperatingConditions() const override;
    uint8_t SdRevision() const override;
    uint8_t Capability() const override;
    bool SupportsMasterPowerControl() const override;
    bool Powered() const override;
    uint8_t FunctionsReady() const override;
    uint8_t FunctionInterruptsPending() const override;
    void FunctionsEnabled(uint8_t io_enable) override;
    void TransferEnded(uint32_t function, bool write) override;
    uint32_t CisPointer(uint32_t function) const override;
    uint8_t CisByte(uint32_t addr) const override;
    uint8_t ReadVendorCccr(uint32_t addr) override;
    void WriteVendorCccr(uint32_t addr, uint8_t value) override;
    uint8_t ReadFunction(uint32_t function, uint32_t addr) override;
    void WriteFunction(uint32_t function, uint32_t addr, uint8_t value) override;
    void ReadFunctionBlock(uint32_t function, uint32_t addr, bool increment, uint8_t* out,
                           uint32_t bytes) override;
    void WriteFunctionBlock(uint32_t function, uint32_t addr, bool increment,
                            const uint8_t* data, uint32_t bytes) override;
    void ResetFunctions() override;
    void SaveFunctions(StateWriter& w) override;
    void RestoreFunctions(StateReader& r) override;

private:
    void ApplyPower(bool was_powered);

    uint32_t WindowBase() const;
    uint32_t BackplaneAddress(uint32_t function, uint32_t addr, uint32_t bytes) const;
    bool WholeWords(uint32_t function, uint32_t addr, bool increment, uint32_t bytes) const;
    uint8_t ChipClkCsr() const;

    std::array<bool, kEnableInputCount> enable_{};
    std::array<bool, kSupplyCount>      supply_{};
    std::vector<uint8_t>                cis_;
    std::array<uint8_t, 3>              window_{};
    uint8_t                             clk_request_ = 0u;
    uint8_t                             pull_up_     = 0u;
    uint8_t                             watermark_   = 0u;
};

}
