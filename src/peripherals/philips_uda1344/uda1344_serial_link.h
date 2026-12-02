#pragma once

#include "../intel_sa1111/sa1111_l3_codec.h"

#include <cstdint>

namespace cerfcore {

class Uda1344SerialLink {
public:
    void SetCodecFormat(uint8_t format) { codec_format_ = format; }

    void ToCodec(int16_t* samples, uint32_t frames, Sa1111SerialFormat host) const;
    void FromCodec(int16_t* samples, uint32_t frames, Sa1111SerialFormat host) const;

private:
    struct Window {
        uint32_t start;
        uint32_t bits;
        bool     left_on_high;
    };

    Window CodecInputWindow() const;
    Window CodecOutputWindow() const;

    uint8_t codec_format_ = 0u;
};

}
