#pragma once

#include <cerfcore/core/service.h>
#include <cerfcore/state/state_stream.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace cerfcore {

class BroadcomBcm4329Hci : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Reset();
    bool Execute(uint16_t opcode, const uint8_t* params, size_t n, std::vector<uint8_t>& ret);
    bool EventEnabled(uint64_t event_bit);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    static constexpr size_t kAfhClassificationBytes = 10u;
    static constexpr size_t kEirBytes               = 240u;

    std::mutex                                   mu_;
    uint64_t                                     event_mask_      = 0u;
    uint16_t                                     page_timeout_    = 0u;
    uint8_t                                      inquiry_mode_    = 0u;
    uint8_t                                      ssp_mode_        = 0u;
    uint8_t                                      scan_enable_     = 0u;
    uint32_t                                     class_of_device_ = 0u;
    std::array<uint8_t, kAfhClassificationBytes> afh_host_classification_{};
    uint8_t                                      eir_fec_ = 0u;
    std::array<uint8_t, kEirBytes>               eir_{};
};

}
