#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

struct Msm8255AudrecEncoding {
    uint32_t enc_type       = 0u;
    uint32_t sample_rate_hz = 0u;
    uint32_t stereo_mode    = 0u;
    uint32_t encoder_word   = 0u;
};

class Msm8255AudrecControl : public Service {
public:
    using Service::Service;

    virtual void StartRecording(uint32_t stream, const Msm8255AudrecEncoding& encoding) = 0;
    virtual void StopRecording(uint32_t stream) = 0;
};

}
