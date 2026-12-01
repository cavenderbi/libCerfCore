#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329Sdpcm : public Service {
public:
    using Service::Service;

    static constexpr uint32_t kControlChannel = 0u;
    static constexpr uint32_t kEventChannel   = 1u;
    static constexpr uint32_t kDataChannel    = 2u;

    bool ShouldRegister() override;

    void HostBytes(const uint8_t* data, uint32_t bytes);
    void HostFrameDone();

    void ReadBytes(uint8_t* out, uint32_t bytes);
    void ReadDone();

    void QueueToHost(uint32_t channel, const std::vector<uint8_t>& payload);
    void QueuePacketToHost(uint32_t channel, const std::vector<uint8_t>& packet, uint8_t rssi);
    void SendCredit();

    bool HandlesBusIovar(const std::string& iovar) const;
    void SetBusIovar(const std::string& iovar, const std::vector<uint8_t>& value);

    void Reset();
    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void Dispatch(uint32_t channel, const uint8_t* payload, uint32_t bytes);

    [[noreturn]] void Unmodeled(const char* what, uint32_t value) const;

    std::vector<uint8_t>             host_frame_;
    std::deque<std::vector<uint8_t>> to_host_;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> deferred_;
    bool                             in_control_    = false;
    uint32_t                         read_cursor_   = 0u;
    uint8_t                          device_seq_    = 0u;
    uint8_t                          next_host_seq_ = 0u;
    uint8_t                          advertised_window_ = 0u;
    uint32_t                         tx_glom_align_ = 0u;
};

}
