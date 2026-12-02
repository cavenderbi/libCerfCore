#include "uda1344_serial_link.h"

namespace cerfcore {

namespace {

constexpr uint32_t kPhaseBits  = 32u;
constexpr uint32_t kHostBits   = 16u;
constexpr uint32_t kCodecWord  = 20u;
constexpr uint32_t kChannels   = 2u;

constexpr uint8_t kFormatI2s          = 0u;
constexpr uint8_t kFormatLsb16        = 1u;
constexpr uint8_t kFormatLsb18        = 2u;
constexpr uint8_t kFormatLsb20        = 3u;
constexpr uint8_t kFormatMsb          = 4u;
constexpr uint8_t kFormatLsb16MsbOut  = 5u;
constexpr uint8_t kFormatLsb18MsbOut  = 6u;

uint32_t HostOffset(Sa1111SerialFormat host) { return host == Sa1111SerialFormat::I2s ? 1u : 0u; }

uint32_t HostSlot(int16_t sample, Sa1111SerialFormat host) {
    return (static_cast<uint32_t>(static_cast<uint16_t>(sample)) << kHostBits) >> HostOffset(host);
}

int16_t HostSample(uint32_t phase, Sa1111SerialFormat host) {
    return static_cast<int16_t>(static_cast<uint16_t>((phase << HostOffset(host)) >> kHostBits));
}

uint32_t LsbWindowStart(uint32_t bits) { return kPhaseBits - bits; }

}

Uda1344SerialLink::Window Uda1344SerialLink::CodecInputWindow() const {
    switch (codec_format_) {
        case kFormatI2s:         return Window{1u, kCodecWord, false};
        case kFormatMsb:         return Window{0u, kCodecWord, true};
        case kFormatLsb16:
        case kFormatLsb16MsbOut: return Window{LsbWindowStart(16u), 16u, true};
        case kFormatLsb18:
        case kFormatLsb18MsbOut: return Window{LsbWindowStart(18u), 18u, true};
        default:                 return Window{LsbWindowStart(20u), 20u, true};
    }
}

Uda1344SerialLink::Window Uda1344SerialLink::CodecOutputWindow() const {
    switch (codec_format_) {
        case kFormatI2s:   return Window{1u, kCodecWord, false};
        case kFormatLsb16: return Window{LsbWindowStart(16u), 16u, true};
        case kFormatLsb18: return Window{LsbWindowStart(18u), 18u, true};
        case kFormatLsb20: return Window{LsbWindowStart(20u), 20u, true};
        default:           return Window{0u, kCodecWord, true};
    }
}

void Uda1344SerialLink::ToCodec(int16_t* samples, uint32_t frames, Sa1111SerialFormat host) const {
    const Window   w    = CodecInputWindow();
    const uint32_t left = w.left_on_high ? 1u : 0u;
    for (uint32_t f = 0; f < frames; ++f) {
        int16_t* frame = samples + f * kChannels;
        const uint32_t phase[kChannels] = {HostSlot(frame[0], host), HostSlot(frame[1], host)};
        for (uint32_t c = 0; c < kChannels; ++c) {
            const uint32_t raw  = (phase[c == 0u ? left : 1u - left] << w.start) >> (kPhaseBits - w.bits);
            const int32_t  word = static_cast<int32_t>(raw << (kPhaseBits - w.bits)) >> (kPhaseBits - w.bits);
            frame[c] = static_cast<int16_t>(word >> (w.bits - kHostBits));
        }
    }
}

void Uda1344SerialLink::FromCodec(int16_t* samples, uint32_t frames, Sa1111SerialFormat host) const {
    const Window   w    = CodecOutputWindow();
    const uint32_t left = w.left_on_high ? 1u : 0u;
    const uint32_t mask = (1u << w.bits) - 1u;
    for (uint32_t f = 0; f < frames; ++f) {
        int16_t* frame = samples + f * kChannels;
        uint32_t phase[kChannels] = {};
        for (uint32_t c = 0; c < kChannels; ++c) {
            const uint32_t word = static_cast<uint32_t>(static_cast<int32_t>(frame[c]) * (1 << (w.bits - kHostBits))) & mask;
            phase[c == 0u ? left : 1u - left] = (word << (kPhaseBits - w.bits)) >> w.start;
        }
        frame[0] = HostSample(phase[0], host);
        frame[1] = HostSample(phase[1], host);
    }
}

}
