#pragma once

#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

class Uda1344CaptureDsp {
public:
    void PowerUp(bool dc_filter);
    void PowerDown();
    void SetDcFilter(bool on) { dc_filter_ = on; }
    bool Process(int16_t* samples, uint32_t frames);

    void Save(StateWriter& w) const;
    void Restore(StateReader& r);

private:
    static constexpr uint32_t kChannels = 2u;

    bool     powered_     = false;
    bool     dc_filter_   = false;
    uint32_t hold_frames_ = 0;
    double   x1_[kChannels] = {};
    double   y1_[kChannels] = {};
};

}
