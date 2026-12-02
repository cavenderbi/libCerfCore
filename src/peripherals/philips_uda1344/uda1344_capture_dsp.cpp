#include "uda1344_capture_dsp.h"

#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <cmath>

namespace cerfcore {

namespace {

constexpr double kPi = 3.14159265358979323846;

constexpr uint32_t kHoldFramesDcOff = 1024u;
constexpr uint32_t kHoldFramesDcOn  = 12288u;

constexpr double kDcCornerPerSample = 3.808699124054419e-05;

constexpr double kSampleMax = 32767.0;
constexpr double kSampleMin = -32768.0;

double DcPoleCoefficient() {
    const double k = std::tan(kPi * kDcCornerPerSample);
    return (1.0 - k) / (1.0 + k);
}

double DcGain() { return 1.0 / (1.0 + std::tan(kPi * kDcCornerPerSample)); }

}

void Uda1344CaptureDsp::PowerUp(bool dc_filter) {
    powered_     = true;
    dc_filter_   = dc_filter;
    hold_frames_ = dc_filter ? kHoldFramesDcOn : kHoldFramesDcOff;
    std::fill(std::begin(x1_), std::end(x1_), 0.0);
    std::fill(std::begin(y1_), std::end(y1_), 0.0);
}

void Uda1344CaptureDsp::PowerDown() {
    powered_     = false;
    hold_frames_ = 0u;
}

bool Uda1344CaptureDsp::Process(int16_t* samples, uint32_t frames) {
    if (!powered_) {
        std::fill(samples, samples + frames * kChannels, int16_t{0});
        return false;
    }
    const uint32_t held = std::min(hold_frames_, frames);
    std::fill(samples, samples + held * kChannels, int16_t{0});
    hold_frames_ -= held;
    if (!dc_filter_) return held < frames;
    const double pole = DcPoleCoefficient();
    const double gain = DcGain();
    for (uint32_t f = held; f < frames; ++f) {
        for (uint32_t c = 0; c < kChannels; ++c) {
            const double x = samples[f * kChannels + c];
            const double y = gain * (x - x1_[c]) + pole * y1_[c];
            x1_[c] = x;
            y1_[c] = y;
            samples[f * kChannels + c] = static_cast<int16_t>(std::clamp(std::nearbyint(y), kSampleMin, kSampleMax));
        }
    }
    return held < frames;
}

void Uda1344CaptureDsp::Save(StateWriter& w) const {
    w.Write<uint8_t>("uda1344_adc_powered", powered_ ? 1u : 0u);
    w.Write<uint32_t>("uda1344_adc_hold_frames", hold_frames_);
    w.Write("uda1344_dc_x1_left", x1_[0]);
    w.Write("uda1344_dc_x1_right", x1_[1]);
    w.Write("uda1344_dc_y1_left", y1_[0]);
    w.Write("uda1344_dc_y1_right", y1_[1]);
}

void Uda1344CaptureDsp::Restore(StateReader& r) {
    uint8_t powered = 0u;
    r.Read("uda1344_adc_powered", powered);
    r.Read("uda1344_adc_hold_frames", hold_frames_);
    r.Read("uda1344_dc_x1_left", x1_[0]);
    r.Read("uda1344_dc_x1_right", x1_[1]);
    r.Read("uda1344_dc_y1_left", y1_[0]);
    r.Read("uda1344_dc_y1_right", y1_[1]);
    powered_ = powered != 0u;
}

}
