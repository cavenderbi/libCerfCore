#pragma once

#include "msm8255_adsp_streams.h"

#include <cerfcore/core/callback_list.h>
#include <cerfcore/core/service.h>
#include "../../host/host_audio_decoder.h"
#include "../../host/host_pcm_queue.h"
#include "../../host/paced_wave_out.h"
#include "../oscillator_ticks.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace cerfcore {

class Msm8255AdspFilters;
class StateReader;
class StateWriter;

class Msm8255AudioMixer : public Service {
public:
    using Service::Service;

    static constexpr uint32_t kRateHz   = HostAudioDecoder::kOutRateHz;
    static constexpr uint32_t kChannels = HostAudioDecoder::kOutChannels;
    static constexpr uint32_t kStreams  = Msm8255AdspStreams::kCount;

    bool ShouldRegister() override;
    void OnReady() override;
    void OnShutdown() override;

    void     Queue(uint32_t stream, const std::vector<int16_t>& samples);
    uint64_t Unplayed(uint32_t stream) const;
    void     Drop(uint32_t stream);
    void     Wake();

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

    void RegisterPlayedListener(std::function<void(uint32_t, uint64_t)> fn) { played_.Add(std::move(fn)); }
    void RegisterTickListener(std::function<void()> fn) { ticked_.Add(std::move(fn)); }

private:
    struct StreamQueue {
        std::vector<int16_t> samples;
        size_t               head = 0;
    };

    bool Active() const;
    void Restart();
    void Start();
    void Stop();
    void OnTick();
    void Rearm();
    void MixStream(uint32_t stream, std::vector<int32_t>& acc);

    Msm8255AdspStreams*     streams_ = nullptr;
    Msm8255AdspFilters*     filters_ = nullptr;
    GuestCycleClock*        clock_   = nullptr;
    GuestCycleClock::Event* event_   = nullptr;

    PacedWaveOut    out_;
    HostPcmQueue    pcm_;
    OscillatorTicks ticks_{emu_, false};

    std::array<StreamQueue, kStreams> queues_{};
    std::vector<int32_t>              acc_;
    std::vector<int32_t>              stream_frames_;
    std::vector<uint8_t>              block_;
    uint64_t                          next_tick_ = 0;
    bool                              running_   = false;
    bool                              streaming_ = false;

    CallbackList<uint32_t, uint64_t> played_;
    CallbackList<>                   ticked_;
};

}
