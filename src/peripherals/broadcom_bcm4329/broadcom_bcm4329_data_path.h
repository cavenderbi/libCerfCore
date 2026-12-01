#pragma once

#include <cerfcore/core/service.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329DataPath : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;
    void OnShutdown() override;

    void HostFrame(const uint8_t* frame, uint32_t bytes, uint32_t interface_index);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    static constexpr size_t kTrailerBytes = 45u;

    void Received(const std::vector<uint8_t>& frame);
    bool Addressed(const uint8_t* destination) const;
    std::array<uint8_t, kTrailerBytes> Trailer(const std::vector<uint8_t>& mpdu) const;
    [[noreturn]] void Unmodeled(const char* what, uint32_t value) const;

    std::string receiver_id_;
};

}
