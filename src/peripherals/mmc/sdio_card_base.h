#pragma once

#include "mmc_card.h"

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <vector>

namespace cerfcore {

namespace cerf_sdio {

constexpr uint8_t kCmdGoIdleState    = 0u;
constexpr uint8_t kCmdSetRelativeAddr = 3u;
constexpr uint8_t kCmdIoSendOpCond   = 5u;
constexpr uint8_t kCmdSelectCard     = 7u;
constexpr uint8_t kCmdSendIfCond     = 8u;
constexpr uint8_t kCmdIoRwDirect     = 52u;
constexpr uint8_t kCmdIoRwExtended   = 53u;
constexpr uint8_t kCmdAppCmd         = 55u;
constexpr uint8_t kAcmdSdSendOpCond  = 41u;

constexpr uint32_t kMaxFunctions = 7u;
constexpr uint32_t kCisBase      = 0x1000u;
constexpr uint32_t kCisEnd       = 0x18000u;

}

class SdioCardBase : public MmcCard {
public:
    using MmcCard::MmcCard;

    MmcCommandResult Command(uint8_t index, uint32_t argument,
                             uint32_t response[4]) override;

    const std::vector<uint8_t>& ReadData() const override { return read_data_; }

    void NextBlock() override;

    void EndDataPhase() override;

    void ReceiveBlock(const uint8_t* data, uint32_t bytes) override;

    void Reset() override;

    bool InterruptAsserted() const override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;

protected:
    virtual uint32_t FunctionCount() const = 0;

    virtual uint8_t CccrRevision() const = 0;

    virtual bool SupportsHighSpeed() const = 0;

    virtual uint32_t OperatingConditions() const = 0;

    virtual uint8_t SdRevision() const = 0;

    virtual uint8_t Capability() const = 0;

    virtual bool SupportsMasterPowerControl() const = 0;

    virtual bool Powered() const = 0;

    virtual uint8_t FunctionsReady() const = 0;

    virtual uint8_t FunctionInterruptsPending() const = 0;

    virtual void FunctionsEnabled(uint8_t io_enable) = 0;

    virtual void TransferEnded(uint32_t function, bool write) = 0;

    virtual uint32_t CisPointer(uint32_t function) const = 0;

    virtual uint8_t CisByte(uint32_t addr) const = 0;

    virtual uint8_t ReadVendorCccr(uint32_t addr) = 0;
    virtual void WriteVendorCccr(uint32_t addr, uint8_t value) = 0;

    virtual uint8_t ReadFunction(uint32_t function, uint32_t addr) = 0;
    virtual void WriteFunction(uint32_t function, uint32_t addr, uint8_t value) = 0;

    virtual void ReadFunctionBlock(uint32_t function, uint32_t addr, bool increment,
                                   uint8_t* out, uint32_t bytes);
    virtual void WriteFunctionBlock(uint32_t function, uint32_t addr, bool increment,
                                    const uint8_t* data, uint32_t bytes);

    virtual void ResetFunctions() = 0;

    virtual void SaveFunctions(StateWriter& w) = 0;
    virtual void RestoreFunctions(StateReader& r) = 0;

    uint32_t EnabledFunctions() const { return io_enable_; }
    uint32_t InterruptEnables() const { return int_enable_; }

    [[noreturn]] void Unmodeled(const char* what, uint32_t function, uint32_t addr,
                                uint32_t value) const;

    void SignalInterruptChange();

private:
    enum class State : uint8_t { Init, Ready, Standby, Command, Transfer };

    uint32_t Direct(uint32_t argument);
    MmcCommandResult Extended(uint32_t argument, uint32_t response[4]);

    uint8_t ReadByte(uint32_t function, uint32_t addr);
    void WriteByte(uint32_t function, uint32_t addr, uint8_t value);

    uint8_t ReadCommon(uint32_t addr);
    void WriteCommon(uint32_t addr, uint8_t value);

    uint32_t BlockSize(uint32_t function) const;
    uint32_t R5(uint8_t data) const;

    void FillReadBlock();

    State   state_        = State::Init;
    uint16_t rca_          = 0u;
    uint8_t  io_enable_    = 0u;
    uint8_t  int_enable_   = 0u;
    uint8_t  bus_control_  = 0u;
    uint8_t  capability_e4mi_ = 0u;
    uint8_t  high_speed_enabled_ = 0u;
    uint8_t  master_power_enabled_ = 0u;
    std::array<uint16_t, cerf_sdio::kMaxFunctions + 1u> block_size_{};

    bool     ext_write_      = false;
    bool     ext_increment_  = false;
    uint32_t ext_function_   = 0u;
    uint32_t ext_addr_       = 0u;
    uint32_t ext_block_      = 0u;
    uint32_t ext_blocks_left_ = 0u;
    std::vector<uint8_t> read_data_;
};

}
