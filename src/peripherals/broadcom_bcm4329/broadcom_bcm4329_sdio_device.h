#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329SdioDevice : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t Read(uint32_t offset) const;
    void Write(uint32_t offset, uint32_t value);

    bool Function2Ready() const;
    bool BackplaneResetOnSdioReset() const;
    bool InterruptToHost() const;
    uint32_t HostProtocolWord() const;

    void SetFunction2Ready(bool ready);
    void PostToHost(uint32_t mailbox_bits, uint32_t data);
    void RaiseToHost(uint32_t mailbox_bits);

    void PowerOnReset();
    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    [[noreturn]] void Unmodeled(const char* what, uint32_t offset, uint32_t value) const;

    uint32_t core_control_         = 0u;
    uint32_t int_status_           = 0u;
    uint32_t host_int_mask_        = 0u;
    uint32_t to_sb_mailbox_data_   = 0u;
    uint32_t to_host_mailbox_data_ = 0u;
};

}
