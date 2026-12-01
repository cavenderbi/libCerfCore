#pragma once

#include "msm8255_adsp_streams.h"
#include "msm8255_adsp_task.h"

#include <cerfcore/core/service.h>
#include "../../host/host_audio_decoder.h"

#include <array>
#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

class Msm8255AdspFilters : public Service {
public:
    using Service::Service;

    static constexpr uint32_t kCoppTarget = Msm8255AdspStreams::kCount;
    static constexpr uint32_t kTargets    = kCoppTarget + 1u;
    static constexpr uint32_t kChannels   = HostAudioDecoder::kOutChannels;

    bool ShouldRegister() override;

    void ConfigureEqualizer(uint32_t target, const Msm8255AdspCommand& command);
    void Process(uint32_t target, int32_t* frames, uint32_t count);
    void ClearHistory(uint32_t target);
    void Reset();

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    static constexpr uint32_t kMaxBands = 12u;

    struct Band {
        int32_t  b[3]  = {0, 0, 0};
        int32_t  a[2]  = {0, 0};
        uint32_t shift = 0;
    };

    struct Taps {
        double x1 = 0.0;
        double x2 = 0.0;
        double y1 = 0.0;
        double y2 = 0.0;
    };

    struct Equalizer {
        bool                                             enabled = false;
        uint32_t                                         bands   = 0;
        std::array<Band, kMaxBands>                      coeffs{};
        std::array<std::array<Taps, kChannels>, kMaxBands> taps{};
    };

    std::array<Equalizer, kTargets> targets_{};
};

}
