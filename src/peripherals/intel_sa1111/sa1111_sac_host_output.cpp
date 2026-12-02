#include "sa1111_sac_host_output.h"

#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/instance_threads.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/hibernation.h>
#include "../../core/board_parts.h"
#include "intel_sa1111_part_id.h"
#include "sa1111_audio_switch.h"
#include "sa1111_l3_codec.h"
#include "sa1111_sac_tx_stream.h"

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint16_t kChannels       = 2u;
constexpr uint16_t kBitsPerSample  = 16u;
constexpr uint32_t kHostIdleRateHz = 44100u;
constexpr uint32_t kWordBytes      = 4u;
constexpr uint64_t kRenderWords    = 256u;
constexpr uint64_t kMaxRenderWords = PacedWaveOut::kMaxBlock / kWordBytes;

}

bool Sa1111SacHostOutput::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::IntelSa1111);
}

void Sa1111SacHostOutput::OnReady() {
    switch_    = &emu_.Get<Sa1111AudioSwitch>();
    codec_     = &emu_.Get<Sa1111L3Codec>();
    stream_    = &emu_.Get<Sa1111SacTxStream>();
    clock_     = &emu_.Get<GuestCycleClock>();
    render_ev_ = clock_->Add([this] { CatchUp(clock_->Cycles()); });
    speaker_on_ = switch_->SpeakerOn();
    switch_->RegisterChangeListener([this] { SpeakerChanged(); });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] { speaker_on_ = switch_->SpeakerOn(); });
    out_.Start(emu_.Get<Fatal>(), emu_.Get<InstanceThreads>(), emu_.TryGet<AudioOutputs>(), "Sa1111Sac", kHostIdleRateHz, kChannels, kBitsPerSample);
    rate_ = kHostIdleRateHz;
}

void Sa1111SacHostOutput::OnShutdown() { out_.Stop(); }

void Sa1111SacHostOutput::SetRate(uint64_t fs_num, uint64_t fs_den) {
    CatchUp(clock_->Cycles());
    const uint32_t rate = static_cast<uint32_t>(GuestCycleClock::Rate{fs_num, fs_den}.RoundedHz());
    if (rate == rate_) return;
    rate_ = rate;
    out_.SetFormat(rate, kChannels, kBitsPerSample);
}

void Sa1111SacHostOutput::Begin() {
    if (active_) return;
    out_.BeginAudioOut();
    active_ = true;
}

void Sa1111SacHostOutput::End() {
    CatchUp(clock_->Cycles());
    const uint64_t landed = stream_->NextWordIndex();
    if (landed > pending_first_) Render(std::min<uint64_t>(landed - pending_first_, pending_.size()));
    pending_.clear();
    clock_->Disarm(render_ev_);
    if (active_) out_.FinishAudioOut();
    active_ = false;
}

void Sa1111SacHostOutput::Queue(uint64_t now, uint64_t first_word, const uint8_t* data, uint32_t bytes) {
    CatchUp(now);
    pending_first_ = first_word - pending_.size();
    for (uint32_t off = 0; off + kWordBytes <= bytes; off += kWordBytes) pending_.push_back(cerf::le::U32(data, off));
    ArmRender(now);
}

void Sa1111SacHostOutput::CatchUp(uint64_t now) {
    if (pending_.empty()) {
        clock_->Disarm(render_ev_);
        return;
    }
    const uint64_t played = stream_->PlayedWords(now);
    if (played > pending_first_) Render(std::min<uint64_t>(played - pending_first_, pending_.size()));
    ArmRender(now);
}

void Sa1111SacHostOutput::Render(uint64_t words) {
    while (words != 0u) {
        const uint32_t count = static_cast<uint32_t>(std::min(words, kMaxRenderWords));
        samples_.resize(static_cast<size_t>(count) * kChannels);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t word = pending_.front();
            pending_.pop_front();
            samples_[2u * i]      = static_cast<int16_t>(word & 0xFFFFu);
            samples_[2u * i + 1u] = static_cast<int16_t>(word >> 16);
        }
        codec_->RenderPlayback(samples_.data(), count, format_);
        if (!speaker_on_) std::fill(samples_.begin(), samples_.end(), int16_t{0});
        staging_.resize(static_cast<size_t>(count) * kWordBytes);
        for (size_t s = 0; s < samples_.size(); ++s) {
            cerf::le::Put16(staging_.data() + 2u * s, static_cast<uint16_t>(samples_[s]));
        }
        out_.QueueOutput(staging_.data(), count * kWordBytes);
        pending_first_ += count;
        words          -= count;
    }
}

void Sa1111SacHostOutput::ArmRender(uint64_t now) {
    if (pending_.empty() || !stream_->Running()) {
        clock_->Disarm(render_ev_);
        return;
    }
    const uint64_t target = pending_first_ + std::min<uint64_t>(pending_.size(), kRenderWords);
    clock_->Arm(render_ev_, std::max(now + 1u, stream_->CycleOfWord(target)));
}

void Sa1111SacHostOutput::SpeakerChanged() {
    CatchUp(clock_->Cycles());
    speaker_on_ = switch_->SpeakerOn();
    LOG(Periph, "[Sa1111Sac] speaker %s at word %llu, %zu words not yet played\n", speaker_on_ ? "on" : "off",
        static_cast<unsigned long long>(pending_first_), pending_.size());
}

void Sa1111SacHostOutput::SetSerialFormat(Sa1111SerialFormat format) {
    if (format == format_) return;
    CatchUp(clock_->Cycles());
    format_ = format;
}

void Sa1111SacHostOutput::Drop() {
    pending_.clear();
    clock_->Disarm(render_ev_);
    out_.StopAudioOut();
    active_ = false;
    rate_   = 0u;
}

REGISTER_SERVICE(Sa1111SacHostOutput);

}
