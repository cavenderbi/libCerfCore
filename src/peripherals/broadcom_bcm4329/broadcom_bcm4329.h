#pragma once

#include <cerfcore/core/service.h>
#include "../serial/serial_endpoint.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace cerfcore {

class BroadcomBcm4329 : public Service, public SerialEndpoint {
public:
    using Service::Service;

    static constexpr uint32_t kEnableInputCount = 2u;

    bool ShouldRegister() override;
    void OnReady() override;

    void SetSupply(bool on);
    void SetEnableInput(uint32_t input, bool high);

    void OnGuestTx(const uint8_t* data, size_t n) override;
    void OnControlLines(bool dtr, bool rts) override;
    void OnBreak(bool on) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;

private:
    static constexpr size_t kMaxCommandBytes   = 4u + 255u;
    static constexpr size_t kMaxHeldBytes      = 3u + 255u + 2u;
    static constexpr size_t kBdAddrBytes       = 6u;
    static constexpr size_t kLocalNameBytes    = 248u;
    static constexpr size_t kSleepParamBytes      = 12u;
    static constexpr size_t kSleepParamShortBytes = 10u;
    static constexpr size_t kPcmParamBytes     = 5u;

    bool PoweredLocked() const { return supply_ && enables_[0] && enables_[1]; }
    void PowerChanged(bool was);
    void PowerOffLocked();
    void TakeByte(uint8_t byte);
    void Execute(uint16_t opcode, const uint8_t* params, size_t n);
    bool ExecuteConfig(uint16_t opcode, const uint8_t* params, size_t n);
    bool ExecuteHci(uint16_t opcode, const uint8_t* params, size_t n);
    bool ExecuteFm(uint16_t opcode, const uint8_t* params, size_t n);
    bool ExecuteInquiry(uint16_t opcode, const uint8_t* params, size_t n);
    void InquiryComplete();
    void CommandComplete(uint16_t opcode, const uint8_t* ret, size_t n);
    void CommandStatus(uint8_t status, uint16_t opcode);
    void Send(const uint8_t* data, size_t n);
    void RequireHostBaud(uint32_t baud, const char* what);

    std::mutex mu_;
    bool       supply_                     = false;
    bool       enables_[kEnableInputCount] = {false, false};
    bool       host_rts_                   = false;
    bool       minidriver_                 = false;
    uint8_t    uart_clock_                 = 0u;
    uint32_t   baud_                       = 0u;

    std::array<uint8_t, kBdAddrBytes>     bd_addr_{};
    std::array<uint8_t, kLocalNameBytes>  local_name_{};
    std::array<uint8_t, kSleepParamBytes> sleep_params_{};
    std::array<uint8_t, kPcmParamBytes>   sco_pcm_params_{};
    std::array<uint8_t, kPcmParamBytes>   pcm_format_params_{};
    uint8_t                               sco_time_slot_  = 0u;
    uint8_t                               afh_assessment_ = 0u;

    std::array<uint8_t, kMaxCommandBytes> packet_{};
    uint32_t                              packet_bytes_ = 0u;
    std::array<uint8_t, kMaxHeldBytes>    held_{};
    uint32_t                              held_bytes_ = 0u;
    uint32_t                              held_baud_  = 0u;
};

}
