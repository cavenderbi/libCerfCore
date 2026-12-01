#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace cerfcore {

class HostAacEncoder {
public:
    HostAacEncoder();
    ~HostAacEncoder();
    HostAacEncoder(const HostAacEncoder&)            = delete;
    HostAacEncoder& operator=(const HostAacEncoder&) = delete;

    bool     Open(uint32_t sample_rate, uint32_t channels, uint32_t bit_rate);
    void     Close();
    bool     IsOpen() const;
    uint32_t FrameSamples() const;
    uint32_t PrimingFrames() const;
    bool     Encode(const int16_t* interleaved, std::vector<std::vector<uint8_t>>& packets);

private:
    struct State;

    std::unique_ptr<State> state_;
};

}
