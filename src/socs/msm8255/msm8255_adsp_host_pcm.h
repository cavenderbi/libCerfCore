#pragma once

#include "msm8255_adsp_adec_format.h"
#include "msm8255_adsp_streams.h"
#include "../../host/host_audio_decoder.h"

#include <cerfcore/core/callback_list.h>
#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <utility>
#include <vector>

namespace cerfcore {

class EmulatedMemory;
class Msm8255Adsp;
class StateReader;
class StateWriter;
struct Msm8255AdspCommand;

class Msm8255AdspHostPcm : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    void Configure(uint32_t stream, const Msm8255AdspCommand& command);
    void Refresh(uint32_t stream, const Msm8255AdspCommand& command);
    void FlushOutput(uint32_t stream);
    void Deliver(uint32_t stream, const Msm8255AdecStreamInfo& info, uint32_t rate, uint32_t channels,
                 const std::vector<int16_t>& pcm, const std::vector<HostAudioSpan>& spans);
    void EndOfStream(uint32_t stream, int64_t pts);
    bool Drained(uint32_t stream) const;
    void Drop(uint32_t stream);
    void Reset();

    void RegisterDrainedListener(std::function<void(uint32_t)> fn) { drained_.Add(std::move(fn)); }

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    struct OutputBuffer {
        uint32_t address = 0;
        uint32_t length  = 0;
    };

    struct Block {
        int64_t              pts      = 0;
        uint32_t             rate     = 0;
        uint32_t             channels = 0;
        std::vector<int16_t> samples;
    };

    struct Lane {
        bool                     enabled     = false;
        uint32_t                 max_buffers = 0;
        std::deque<OutputBuffer> buffers;
        std::deque<Block>        blocks;
        uint32_t                 write_count = 0;
        bool                     info_sent   = false;
        Msm8255AdecStreamInfo    info{};
        int64_t                  next_pts    = 0;
        bool                     eos_pending = false;
        int64_t                  eos_pts     = 0;
    };

    void Pump(uint32_t stream);
    void Fill(uint32_t stream, const OutputBuffer& buffer);
    void PostStreamInfo(uint32_t stream, uint32_t decoder_type);
    void Clear(Lane& lane);

    Msm8255Adsp*        adsp_    = nullptr;
    Msm8255AdspStreams* streams_ = nullptr;
    EmulatedMemory*     memory_  = nullptr;

    std::array<Lane, Msm8255AdspStreams::kCount> lanes_{};
    std::vector<uint8_t>                         staging_;
    CallbackList<uint32_t>                       drained_;
};

}
