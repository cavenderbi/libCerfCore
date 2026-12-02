#pragma once

#include <cstdint>

namespace cerfcore {

struct Uda1344DacSettings {
    uint8_t volume   = 0;
    uint8_t bass     = 0;
    uint8_t treble   = 0;
    uint8_t emphasis = 0;
    uint8_t mode     = 0;
    bool    mute     = false;
};

class Uda1344PlaybackDsp {
public:
    void Configure(const Uda1344DacSettings& settings);
    void Reset();
    void Process(int16_t* samples, uint32_t frames);

private:
    struct OnePole {
        double b0 = 1.0;
        double b1 = 0.0;
        double a1 = 0.0;
    };
    struct Section {
        double x1 = 0.0;
        double y1 = 0.0;
        double Run(const OnePole& f, double x);
    };
    struct Channel {
        Section emphasis;
        Section bass;
        Section treble;
    };

    static constexpr uint32_t kChannels = 2u;

    double NextMuteFactor();

    OnePole  emphasis_;
    OnePole  bass_low_pass_;
    OnePole  treble_high_pass_;
    bool     emphasis_on_  = false;
    double   bass_extra_   = 0.0;
    double   treble_extra_ = 0.0;
    double   volume_gain_  = 1.0;
    bool     mute_         = false;
    uint32_t mute_step_    = 0;
    Channel  channels_[kChannels];
};

}
