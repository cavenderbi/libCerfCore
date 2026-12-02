#include "msm8255_adsp.h"
#include "msm8255_adsp_image.h"
#include "msm8255_adsp_task.h"
#include "msm8255_reg_fields.h"
#include "msm8255_audrec_control.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/instance_threads.h>
#include <cerfcore/core/log.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/host/audio_inputs.h>
#include <cerfcore/state/state_stream.h>
#include "../oscillator_ticks.h"
#include "../../execution/guest_cycle_clock.h"
#include "../../host/audio_activity.h"
#include "../../host/host_aac_encoder.h"
#include "../../host/wave_in_fifo.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint32_t kRecorders = 3u;

struct RecorderSlot {
    uint32_t module;
    uint32_t cmd_queue;
    uint32_t bitstream_queue;
};

constexpr std::array<RecorderSlot, kRecorders> kRecorderSlots = {{
    {kMsm8255AdspModuleAudRec0, 37u, 36u},
    {kMsm8255AdspModuleAudRec1, 39u, 38u},
    {kMsm8255AdspModuleAudRec2, 42u, 41u},
}};

constexpr uint32_t kCmdMemCfg       = 0x0000u;
constexpr uint32_t kCmdPacketExtPtr = 0x0000u;

constexpr uint32_t kOffCmdId       = 0u;
constexpr uint32_t kOffIntmCount   = 1u;
constexpr uint32_t kOffAddrMsw     = 2u;
constexpr uint32_t kOffAddrLsw     = 3u;
constexpr uint32_t kOffBufNumber   = 4u;
constexpr uint32_t kOffReadLsw     = 1u;
constexpr uint32_t kReadCountWords = 2u;

constexpr uint32_t kMsgFatalError      = 0x0001u;
constexpr uint32_t kFatalErrorNoPacket = 0x0000u;
constexpr uint32_t kMsgUpPacketReady = 0x0002u;
constexpr uint32_t kMsgMemCfgDone    = 0x0003u;


constexpr uint32_t kEncodeEnable  = 0x8000u;
constexpr uint32_t kEncTypeAac    = 0x01u;
constexpr uint32_t kEncTypeExtWav = 0x0Fu;
constexpr uint32_t kStereoModeMono   = 0u;
constexpr uint32_t kStereoModeStereo = 1u;

constexpr uint32_t kAacFrameSamples    = 1024u;
constexpr uint32_t kAacPacketSlotBytes = 1544u;
constexpr uint32_t kPcmSampleBytes     = 2u;
constexpr uint32_t kFrameLengthMax     = 0xFFFFu;
constexpr uint32_t kOffFrameCountLsw = 0u;
constexpr uint32_t kOffFrameCountMsw = 2u;
constexpr uint32_t kOffFrameLength   = 4u;
constexpr uint32_t kOffErasedPcm     = 6u;
constexpr uint32_t kOffFrameData     = 8u;

constexpr uint64_t kUnprogrammedSampleRate = 1u;

constexpr uint32_t kQualityFractionBits = 12u;
constexpr uint32_t kQualityMin          = 0x0800u;
constexpr uint32_t kQualityMax          = 0x4000u;
constexpr uint16_t kMicSampleBits       = 16u;
constexpr uint32_t kMonoChannels        = 1u;
constexpr uint32_t kStereoChannels      = 2u;
constexpr size_t   kMicFifoBytes        = 65536u;
constexpr char     kMicLogTag[]         = "Msm8255Microphone";

class Recorder : public Msm8255AdspTask {
public:
    Recorder(CerfEmulator& emu, const RecorderSlot& slot) : emu_(emu), slot_(slot), samples_(emu, true) {}

    void Attach() {
        clock_       = &emu_.Get<GuestCycleClock>();
        frame_event_ = clock_->Add([this] { FrameDue(); });
        samples_.Attach(kUnprogrammedSampleRate, kUnprogrammedSampleRate);
        clock_->RegisterRateListener([this] {
            samples_.Rescale();
            Rearm();
        });
        activity_ = &emu_.Get<AudioActivity>();
        mic_.Start(emu_.Get<InstanceThreads>(), emu_.TryGet<AudioInputs>(), kMicLogTag, kMicFifoBytes);
    }

    void Shutdown() { mic_.Stop(); }

    uint32_t Module() const override { return slot_.module; }

    void Command(const Msm8255AdspCommand& command) override {
        const uint32_t cmd_id = command.words[kOffCmdId];
        if (command.queue == slot_.cmd_queue && cmd_id == kCmdMemCfg) {
            MemCfg(command);
            return;
        }
        if (command.queue == slot_.bitstream_queue && cmd_id == kCmdPacketExtPtr) {
            read_count_ = static_cast<uint32_t>(command.Field(kOffReadLsw, kReadCountWords));
            return;
        }
        emu_.Get<Fatal>().Die("msm8255 adsp audrec: command 0x%04X on queue %u of module 0x%08X is not modeled",
                              cmd_id, command.queue, slot_.module);
    }

    void EnableChanged(bool enabled) override {
        if (!enabled) Stop();
    }

    void Reset() override {
        Stop();
        ring_pa_      = 0u;
        ring_slots_   = 0u;
        intm_count_   = 0u;
        write_count_  = 0u;
        read_count_   = 0u;
        frame_count_  = 0u;
        stereo_mode_  = kStereoModeMono;
    }

    void Start(const Msm8255AudrecEncoding& encoding) {
        const uint32_t format = encoding.enc_type & ~kEncodeEnable;
        if (ring_slots_ == 0u || encoding.sample_rate_hz == 0u ||
            (encoding.stereo_mode != kStereoModeMono && encoding.stereo_mode != kStereoModeStereo) ||
            !EncoderWordModeled(format, encoding.encoder_word, encoding.stereo_mode)) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audrec: recording type 0x%04X at %u Hz, stereo mode %u, encoder word 0x%04X, ring of %u "
                "slots is not modeled",
                encoding.enc_type, encoding.sample_rate_hz, encoding.stereo_mode, encoding.encoder_word, ring_slots_);
        }
        format_       = format;
        stereo_mode_  = encoding.stereo_mode;
        sample_rate_  = encoding.sample_rate_hz;
        encoder_word_ = encoding.encoder_word;
        OpenHost();
        samples_.SetOscRate(encoding.sample_rate_hz, 1u);
        next_frame_tick_ = samples_.Now() + FrameSamples();
        recording_       = true;
        Rearm();
    }

    void Stop() {
        if (recording_) {
            LOG(SocIis, "msm8255 adsp audrec: module 0x%08X stops recording after %u frames\n", slot_.module,
                frame_count_);
        }
        recording_ = false;
        clock_->Disarm(frame_event_);
        encoder_.Close();
        packets_.clear();
        history_.clear();
    }

    void SaveState(StateWriter& w) override {
        w.Write("audrec_ring_pa", ring_pa_);
        w.Write("audrec_ring_slots", ring_slots_);
        w.Write("audrec_intm_count", intm_count_);
        w.Write("audrec_write_count", write_count_);
        w.Write("audrec_read_count", read_count_);
        w.Write("audrec_frame_count", frame_count_);
        w.Write("audrec_format", format_);
        w.Write("audrec_stereo_mode", stereo_mode_);
        w.Write("audrec_sample_rate", sample_rate_);
        w.Write("audrec_encoder_word", encoder_word_);
        w.Write<uint8_t>("audrec_recording", recording_ ? 1u : 0u);
        w.Write("audrec_next_frame_tick", next_frame_tick_);
        samples_.Save(w, "audrec_sample_clock_");
        w.Write<uint64_t>("audrec_packets", packets_.size());
        for (const std::vector<uint8_t>& packet : packets_) {
            w.Write<uint64_t>("audrec_packet_bytes", packet.size());
            w.WriteBytes("audrec_packet", packet.data(), packet.size());
        }
        w.Write<uint64_t>("audrec_history_samples", history_.size());
        w.WriteBytes("audrec_history", history_.data(), history_.size() * sizeof(int16_t));
    }

    void RestoreState(StateReader& r) override {
        uint8_t recording = 0u;
        r.Read("audrec_ring_pa", ring_pa_);
        r.Read("audrec_ring_slots", ring_slots_);
        r.Read("audrec_intm_count", intm_count_);
        r.Read("audrec_write_count", write_count_);
        r.Read("audrec_read_count", read_count_);
        r.Read("audrec_frame_count", frame_count_);
        r.Read("audrec_format", format_);
        r.Read("audrec_stereo_mode", stereo_mode_);
        r.Read("audrec_sample_rate", sample_rate_);
        r.Read("audrec_encoder_word", encoder_word_);
        r.Read("audrec_recording", recording);
        r.Read("audrec_next_frame_tick", next_frame_tick_);
        samples_.Restore(r, "audrec_sample_clock_");
        uint64_t count = 0;
        r.Read("audrec_packets", count);
        packets_.assign(static_cast<size_t>(count), {});
        for (std::vector<uint8_t>& packet : packets_) {
            uint64_t bytes = 0;
            r.Read("audrec_packet_bytes", bytes);
            packet.resize(static_cast<size_t>(bytes));
            r.ReadBytes("audrec_packet", packet.data(), packet.size());
        }
        r.Read("audrec_history_samples", count);
        history_.resize(static_cast<size_t>(count));
        r.ReadBytes("audrec_history", history_.data(), history_.size() * sizeof(int16_t));
        recording_ = recording != 0u;
    }

    void PostRestore() override {
        encoder_.Close();
        if (recording_) ReopenHost();
        Rearm();
    }

private:
    static uint32_t ChannelsOf(uint32_t stereo_mode) {
        return stereo_mode == kStereoModeStereo ? kStereoChannels : kMonoChannels;
    }

    static bool EncoderWordModeled(uint32_t format, uint32_t word, uint32_t stereo_mode) {
        if (format == kEncTypeAac) return word >= kQualityMin && word <= kQualityMax;
        if (format == kEncTypeExtWav) {
            return word != 0u && uint64_t{word} * ChannelsOf(stereo_mode) * kPcmSampleBytes <= kFrameLengthMax;
        }
        return false;
    }

    uint32_t Channels() const { return ChannelsOf(stereo_mode_); }

    uint32_t FrameSamples() const { return format_ == kEncTypeExtWav ? encoder_word_ : kAacFrameSamples; }

    uint32_t SlotBytes() const {
        if (format_ == kEncTypeExtWav) return kOffFrameData + static_cast<uint32_t>(FrameValues()) * kPcmSampleBytes;
        return kAacPacketSlotBytes;
    }

    void OpenMic() {
        mic_.Clear();
        mic_.Request(sample_rate_, static_cast<uint16_t>(Channels()), kMicSampleBits);
    }

    void OpenPcm() {
        OpenMic();
        LOG(SocIis, "msm8255 adsp audrec: module 0x%08X records %u Hz, %u channels of PCM in frames of %u samples\n",
            slot_.module, sample_rate_, Channels(), FrameSamples());
    }

    void OpenEncoder() {
        const uint32_t channels = Channels();
        const uint32_t bit_rate =
            static_cast<uint32_t>((uint64_t{encoder_word_} * sample_rate_ * channels) >> kQualityFractionBits);
        if (!encoder_.Open(sample_rate_, channels, bit_rate) || encoder_.FrameSamples() != kAacFrameSamples) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: the host AAC encoder for %u Hz, %u channels, %u bit/s does not open",
                                  sample_rate_, channels, bit_rate);
        }
        OpenMic();
        LOG(SocIis, "msm8255 adsp audrec: module 0x%08X records %u Hz, %u channels, %u bit/s\n", slot_.module,
            sample_rate_, channels, bit_rate);
    }

    void OpenHost() {
        if (format_ == kEncTypeExtWav) {
            OpenPcm();
            return;
        }
        OpenEncoder();
        packets_.clear();
        history_.clear();
        pcm_.assign(FrameValues(), 0);
        const uint32_t priming = encoder_.PrimingFrames();
        for (uint32_t i = 0; i < priming && packets_.empty(); ++i) Encode(pcm_.data(), packets_);
        if (packets_.empty()) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: the host AAC encoder emits no packet after %u priming frames",
                                  priming);
        }
    }

    void ReopenHost() {
        if (format_ == kEncTypeExtWav) {
            OpenPcm();
            return;
        }
        OpenEncoder();
        const std::vector<int16_t> replay = std::move(history_);
        history_.clear();
        std::vector<std::vector<uint8_t>> discarded;
        for (size_t at = 0; at + FrameValues() <= replay.size(); at += FrameValues()) Encode(&replay[at], discarded);
    }

    size_t FrameValues() const { return static_cast<size_t>(FrameSamples()) * Channels(); }

    void Encode(const int16_t* frame, std::vector<std::vector<uint8_t>>& packets) {
        if (!encoder_.Encode(frame, packets)) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: the host AAC encoder fails on frame %u", frame_count_);
        }
        history_.insert(history_.end(), frame, frame + FrameValues());
        const size_t keep = static_cast<size_t>(encoder_.PrimingFrames()) * FrameValues();
        if (history_.size() > keep) history_.erase(history_.begin(), history_.end() - static_cast<ptrdiff_t>(keep));
    }

    std::vector<uint8_t> NextPcmFrame() {
        std::vector<uint8_t> frame(FrameValues() * kPcmSampleBytes, 0u);
        if (mic_.Take(frame.data(), frame.size()) != 0u) activity_->MarkRx();
        return frame;
    }

    std::vector<uint8_t> NextFrame() {
        if (format_ == kEncTypeExtWav) return NextPcmFrame();
        pcm_.assign(FrameValues(), 0);
        if (mic_.Take(reinterpret_cast<uint8_t*>(pcm_.data()), pcm_.size() * sizeof(int16_t)) != 0u) {
            activity_->MarkRx();
        }
        Encode(pcm_.data(), packets_);
        if (packets_.empty()) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: the host AAC encoder has no packet for frame %u", frame_count_);
        }
        std::vector<uint8_t> frame = std::move(packets_.front());
        packets_.erase(packets_.begin());
        if (frame.size() > kAacPacketSlotBytes - kOffFrameData) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: an AAC frame of %zu bytes exceeds the packet slot", frame.size());
        }
        return frame;
    }
    void MemCfg(const Msm8255AdspCommand& command) {
        const uint32_t intm  = command.words[kOffIntmCount];
        const uint32_t slots = command.words[kOffBufNumber];
        if (intm == 0u || slots == 0u) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: memory configuration of %u slots, %u per message", slots,
                                  intm);
        }
        Stop();
        ring_pa_     = msm8255_reg_fields::Join(command.words[kOffAddrLsw], command.words[kOffAddrMsw]);
        ring_slots_  = slots;
        intm_count_  = intm;
        write_count_ = 0u;
        read_count_  = 0u;
        frame_count_ = 0u;
        emu_.Get<Msm8255Adsp>().PostMessage(slot_.module, kMsgMemCfgDone, kMsm8255AdspWidth16, {});
    }

    void Rearm() {
        if (recording_) samples_.ArmAt(frame_event_, next_frame_tick_);
    }

    void FrameDue() {
        ++frame_count_;
        if (write_count_ - read_count_ < ring_slots_) {
            WritePacket();
        } else {
            emu_.Get<Msm8255Adsp>().PostMessage(slot_.module, kMsgFatalError, kMsm8255AdspWidth16, {kFatalErrorNoPacket});
        }
        next_frame_tick_ += FrameSamples();
        Rearm();
    }

    void WritePacket() {
        const std::vector<uint8_t> frame = NextFrame();
        auto&          mem  = emu_.Get<EmulatedMemory>();
        const uint32_t slot = ring_pa_ + (write_count_ % ring_slots_) * SlotBytes();
        mem.WriteHalf(slot + kOffFrameCountLsw, static_cast<uint16_t>(msm8255_reg_fields::Low(frame_count_)));
        mem.WriteHalf(slot + kOffFrameCountMsw, static_cast<uint16_t>(msm8255_reg_fields::High(frame_count_)));
        mem.WriteHalf(slot + kOffFrameLength, static_cast<uint16_t>(frame.size()));
        mem.WriteHalf(slot + kOffErasedPcm, 0u);
        mem.CopyIn(slot + kOffFrameData, frame.data(), frame.size());
        ++write_count_;
        if (write_count_ % intm_count_ == 0u) {
            emu_.Get<Msm8255Adsp>().PostMessage(
                slot_.module, kMsgUpPacketReady, kMsm8255AdspWidth16,
                {msm8255_reg_fields::Low(write_count_), msm8255_reg_fields::High(write_count_),
                 msm8255_reg_fields::Low(read_count_), msm8255_reg_fields::High(read_count_)});
        }
    }

    CerfEmulator&           emu_;
    RecorderSlot            slot_;
    OscillatorTicks         samples_;
    GuestCycleClock*        clock_       = nullptr;
    GuestCycleClock::Event* frame_event_ = nullptr;
    uint32_t                ring_pa_     = 0u;
    uint32_t                ring_slots_  = 0u;
    uint32_t                intm_count_  = 0u;
    uint32_t                write_count_ = 0u;
    uint32_t                read_count_  = 0u;
    uint32_t                frame_count_ = 0u;
    uint32_t                format_      = kEncTypeAac;
    uint32_t                stereo_mode_ = kStereoModeMono;
    uint32_t                sample_rate_ = 0u;
    uint32_t                encoder_word_ = 0u;
    bool                    recording_   = false;
    uint64_t                next_frame_tick_ = 0u;
    AudioActivity*          activity_    = nullptr;
    WaveInFifo              mic_;
    HostAacEncoder          encoder_;
    std::vector<int16_t>    pcm_;
    std::vector<std::vector<uint8_t>> packets_;
    std::vector<int16_t>              history_;
};

class Msm8255AdspAudrec : public Msm8255AudrecControl {
public:
    using Msm8255AudrecControl::Msm8255AudrecControl;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetSocId() == SocId::Msm8255;
    }

    void OnReady() override {
        for (uint32_t i = 0; i < kRecorders; ++i) {
            recorders_[i] = std::make_unique<Recorder>(emu_, kRecorderSlots[i]);
            recorders_[i]->Attach();
            emu_.Get<Msm8255Adsp>().RegisterTask(recorders_[i].get());
        }
    }

    void OnShutdown() override {
        for (auto& recorder : recorders_) recorder->Shutdown();
    }

    void StartRecording(uint32_t stream, const Msm8255AudrecEncoding& encoding) override {
        RecorderFor(stream).Start(encoding);
    }

    void StopRecording(uint32_t stream) override { RecorderFor(stream).Stop(); }

private:
    Recorder& RecorderFor(uint32_t stream) {
        if (stream >= kRecorders) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: stream %u has no recorder", stream);
        }
        return *recorders_[stream];
    }

    std::array<std::unique_ptr<Recorder>, kRecorders> recorders_{};
};

}

REGISTER_SERVICE_AS(Msm8255AdspAudrec, Msm8255AudrecControl);

}
