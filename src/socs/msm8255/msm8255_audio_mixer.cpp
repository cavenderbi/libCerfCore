#include "msm8255_audio_mixer.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_adsp_filters.h"
#include "msm8255_adsp_streams.h"
#include "msm8255_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/instance_threads.h>
#include <cerfcore/host/audio_outputs.h>
#include <cerfcore/state/hibernation.h>
#include <cerfcore/state/state_stream.h>
#include "../../host/audio_activity.h"

#include <algorithm>
#include <limits>

namespace cerfcore {

namespace {

constexpr uint32_t kTickFrames  =
    static_cast<uint32_t>(Msm8255AudioMixer::kRateHz * kHostPcmFlushRate.den / kHostPcmFlushRate.num);
constexpr uint32_t kSampleBits  = 16u;
constexpr uint32_t kSampleBytes = kSampleBits / 8u;
constexpr uint32_t kGainShift   = 13u;
constexpr int32_t  kPanRange    = 64;
constexpr char     kLogTag[]    = "Msm8255AudioMixer";

int64_t ChannelGain(const Msm8255AdspGain& gain, bool right) {
    int64_t g = gain.volume;
    if (right && gain.pan < 0) g = g * (kPanRange + gain.pan) / kPanRange;
    if (!right && gain.pan > 0) g = g * (kPanRange - gain.pan) / kPanRange;
    return g;
}

}

REGISTER_SERVICE(Msm8255AudioMixer);

bool Msm8255AudioMixer::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

void Msm8255AudioMixer::OnReady() {
    streams_ = &emu_.Get<Msm8255AdspStreams>();
    filters_ = &emu_.Get<Msm8255AdspFilters>();
    clock_   = &emu_.Get<GuestCycleClock>();
    event_   = clock_->Add([this] { OnTick(); });
    ticks_.Attach(kRateHz, 1u);
    clock_->RegisterRateListener([this] {
        ticks_.Rescale();
        if (running_) ticks_.ArmAt(event_, next_tick_);
    });
    out_.Start(emu_.Get<Fatal>(), emu_.Get<InstanceThreads>(), emu_.TryGet<AudioOutputs>(), kLogTag, kRateHz,
               kChannels, kSampleBits);
    AudioActivity& activity = emu_.Get<AudioActivity>();
    activity.NotePresent();
    pcm_.Attach(out_, activity);
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] { Restart(); });
}

void Msm8255AudioMixer::OnShutdown() { out_.Stop(); }

void Msm8255AudioMixer::Queue(uint32_t stream, const std::vector<int16_t>& samples) {
    StreamQueue& q = queues_[stream];
    if (q.head > q.samples.size() / 2u) {
        q.samples.erase(q.samples.begin(), q.samples.begin() + static_cast<std::ptrdiff_t>(q.head));
        q.head = 0;
    }
    q.samples.insert(q.samples.end(), samples.begin(), samples.end());
    Wake();
}

uint64_t Msm8255AudioMixer::Unplayed(uint32_t stream) const {
    const StreamQueue& q = queues_[stream];
    return (q.samples.size() - q.head) / kChannels;
}

void Msm8255AudioMixer::Drop(uint32_t stream) {
    queues_[stream] = StreamQueue{};
    filters_->ClearHistory(stream);
}

void Msm8255AudioMixer::Wake() {
    if (!running_ && Active()) Start();
}

void Msm8255AudioMixer::SaveState(StateWriter& w) {
    for (const StreamQueue& q : queues_) {
        const uint64_t samples = q.samples.size() - q.head;
        w.Write<uint64_t>("mixer_queue_samples", samples);
        w.WriteBytes("mixer_queue", q.samples.data() + q.head, static_cast<size_t>(samples) * sizeof(int16_t));
    }
    w.Write<uint32_t>("mixer_running", running_ ? 1u : 0u);
    w.Write<uint64_t>("mixer_next_tick", next_tick_);
    ticks_.Save(w, "mixer_");
}

void Msm8255AudioMixer::RestoreState(StateReader& r) {
    for (StreamQueue& q : queues_) {
        uint64_t samples = 0;
        r.Read("mixer_queue_samples", samples);
        q.head = 0;
        q.samples.resize(static_cast<size_t>(samples));
        r.ReadBytes("mixer_queue", q.samples.data(), q.samples.size() * sizeof(int16_t));
    }
    uint32_t running = 0;
    r.Read("mixer_running", running);
    r.Read("mixer_next_tick", next_tick_);
    ticks_.Restore(r, "mixer_");
    running_ = running != 0u;
}

void Msm8255AudioMixer::Restart() {
    clock_->Disarm(event_);
    if (streaming_) pcm_.Abort();
    streaming_ = false;
    if (!running_) return;
    out_.BeginAudioOut();
    streaming_ = true;
    ticks_.ArmAt(event_, next_tick_);
}

bool Msm8255AudioMixer::Active() const {
    for (uint32_t s = 0; s < kStreams; ++s) {
        if (!streams_->Stream(s).paused && Unplayed(s) != 0u) return true;
    }
    return false;
}

void Msm8255AudioMixer::Start() {
    running_ = true;
    if (!streaming_) {
        out_.BeginAudioOut();
        streaming_ = true;
    }
    next_tick_ = ticks_.Now() + kTickFrames;
    ticks_.ArmAt(event_, next_tick_);
}

void Msm8255AudioMixer::Stop() {
    running_ = false;
    clock_->Disarm(event_);
    if (streaming_) pcm_.Finish();
    streaming_ = false;
}

void Msm8255AudioMixer::MixStream(uint32_t stream, std::vector<int32_t>& acc) {
    if (streams_->Stream(stream).paused) return;
    StreamQueue& q      = queues_[stream];
    const size_t frames = static_cast<size_t>(std::min<uint64_t>(kTickFrames, Unplayed(stream)));
    if (frames == 0u) return;
    const Msm8255AdspGain& gain  = streams_->Gain(stream);
    const int64_t          left  = ChannelGain(gain, false);
    const int64_t          right = ChannelGain(gain, true);
    const int16_t*         src   = q.samples.data() + q.head;
    stream_frames_.assign(src, src + frames * kChannels);
    filters_->Process(stream, stream_frames_.data(), static_cast<uint32_t>(frames));
    for (size_t i = 0; i < frames; ++i) {
        acc[i * kChannels]      += static_cast<int32_t>((stream_frames_[i * kChannels] * left) >> kGainShift);
        acc[i * kChannels + 1u] += static_cast<int32_t>((stream_frames_[i * kChannels + 1u] * right) >> kGainShift);
    }
    q.head += frames * kChannels;
    played_.Call(stream, frames);
}

void Msm8255AudioMixer::OnTick() {
    acc_.assign(static_cast<size_t>(kTickFrames) * kChannels, 0);
    for (uint32_t s = 0; s < kStreams; ++s) MixStream(s, acc_);
    filters_->Process(Msm8255AdspFilters::kCoppTarget, acc_.data(), kTickFrames);
    const Msm8255AdspGain& device = streams_->DeviceGain();
    const int64_t gains[kChannels] = {ChannelGain(device, false), ChannelGain(device, true)};
    block_.resize(acc_.size() * kSampleBytes);
    for (size_t i = 0; i < acc_.size(); ++i) {
        const int64_t v = std::clamp<int64_t>((acc_[i] * gains[i % kChannels]) >> kGainShift,
                                              std::numeric_limits<int16_t>::min(),
                                              std::numeric_limits<int16_t>::max());
        cerf::le::Put16(block_.data() + i * kSampleBytes, static_cast<uint16_t>(static_cast<int16_t>(v)));
    }
    pcm_.PushBlock(block_.data(), static_cast<uint32_t>(block_.size()));
    ticked_.Call();
    Rearm();
}

void Msm8255AudioMixer::Rearm() {
    if (!Active()) {
        Stop();
        return;
    }
    next_tick_ += kTickFrames;
    ticks_.ArmAt(event_, next_tick_);
}

}
