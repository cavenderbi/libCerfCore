#include "msm8255_adsp.h"
#include "msm8255_adsp_image.h"
#include "msm8255_adsp_task.h"
#include "msm8255_audrec_control.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/state/state_stream.h>
#include "../oscillator_ticks.h"
#include "../../core/msb_bit_writer.h"
#include "../../execution/guest_cycle_clock.h"

#include <array>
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
constexpr uint32_t kOffReadMsw     = 2u;

constexpr uint32_t kMsgFatalError      = 0x0001u;
constexpr uint32_t kFatalErrorNoPacket = 0x0000u;
constexpr uint32_t kMsgUpPacketReady = 0x0002u;
constexpr uint32_t kMsgMemCfgDone    = 0x0003u;

constexpr uint32_t kHalfBits = 16u;
constexpr uint32_t kHalfMask = 0xFFFFu;

constexpr uint32_t kEncodeEnable = 0x8000u;
constexpr uint32_t kEncTypeAac   = 0x01u;
constexpr uint32_t kStereoModeMono   = 0u;
constexpr uint32_t kStereoModeStereo = 1u;

constexpr uint32_t kAacFrameSamples = 1024u;
constexpr uint32_t kPacketSlotBytes = 1544u;
constexpr uint32_t kOffFrameCountLsw = 0u;
constexpr uint32_t kOffFrameCountMsw = 2u;
constexpr uint32_t kOffFrameLength   = 4u;
constexpr uint32_t kOffErasedPcm     = 6u;
constexpr uint32_t kOffFrameData     = 8u;

constexpr uint32_t kAacSyntaxSce = 0u;
constexpr uint32_t kAacSyntaxCpe = 1u;
constexpr uint32_t kAacSyntaxEnd = 7u;
constexpr uint32_t kAacElementTag = 0u;
constexpr uint32_t kAacSilentGlobalGain = 0u;
constexpr uint32_t kAacOnlyLongSequence = 0u;

constexpr uint64_t kUnprogrammedSampleRate = 1u;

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
    }

    uint32_t Module() const override { return slot_.module; }

    void Command(const Msm8255AdspCommand& command) override {
        const uint32_t cmd_id = command.words[kOffCmdId];
        if (command.queue == slot_.cmd_queue && cmd_id == kCmdMemCfg) {
            MemCfg(command);
            return;
        }
        if (command.queue == slot_.bitstream_queue && cmd_id == kCmdPacketExtPtr) {
            read_count_ = command.words[kOffReadLsw] | (command.words[kOffReadMsw] << kHalfBits);
            return;
        }
        emu_.Get<Fatal>().Die("msm8255 adsp audrec: command 0x%04X on queue %u of module 0x%08X is not modeled",
                              cmd_id, command.queue, slot_.module);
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
        if (ring_slots_ == 0u || (encoding.enc_type & ~kEncodeEnable) != kEncTypeAac ||
            encoding.sample_rate_hz == 0u ||
            (encoding.stereo_mode != kStereoModeMono && encoding.stereo_mode != kStereoModeStereo)) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audrec: recording type 0x%04X at %u Hz, stereo mode %u, ring of %u slots is not modeled",
                encoding.enc_type, encoding.sample_rate_hz, encoding.stereo_mode, ring_slots_);
        }
        stereo_mode_ = encoding.stereo_mode;
        samples_.SetOscRate(encoding.sample_rate_hz, 1u);
        next_frame_tick_ = samples_.Now() + kAacFrameSamples;
        recording_       = true;
        Rearm();
    }

    void Stop() {
        recording_ = false;
        clock_->Disarm(frame_event_);
    }

    void SaveState(StateWriter& w) override {
        w.Write("audrec_ring_pa", ring_pa_);
        w.Write("audrec_ring_slots", ring_slots_);
        w.Write("audrec_intm_count", intm_count_);
        w.Write("audrec_write_count", write_count_);
        w.Write("audrec_read_count", read_count_);
        w.Write("audrec_frame_count", frame_count_);
        w.Write("audrec_stereo_mode", stereo_mode_);
        w.Write<uint8_t>("audrec_recording", recording_ ? 1u : 0u);
        w.Write("audrec_next_frame_tick", next_frame_tick_);
        samples_.Save(w, "audrec_sample_clock_");
    }

    void RestoreState(StateReader& r) override {
        uint8_t recording = 0u;
        r.Read("audrec_ring_pa", ring_pa_);
        r.Read("audrec_ring_slots", ring_slots_);
        r.Read("audrec_intm_count", intm_count_);
        r.Read("audrec_write_count", write_count_);
        r.Read("audrec_read_count", read_count_);
        r.Read("audrec_frame_count", frame_count_);
        r.Read("audrec_stereo_mode", stereo_mode_);
        r.Read("audrec_recording", recording);
        r.Read("audrec_next_frame_tick", next_frame_tick_);
        samples_.Restore(r, "audrec_sample_clock_");
        recording_ = recording != 0u;
    }

    void PostRestore() override { Rearm(); }

private:
    void MemCfg(const Msm8255AdspCommand& command) {
        const uint32_t intm  = command.words[kOffIntmCount];
        const uint32_t slots = command.words[kOffBufNumber];
        if (intm == 0u || slots == 0u) {
            emu_.Get<Fatal>().Die("msm8255 adsp audrec: memory configuration of %u slots, %u per message", slots,
                                  intm);
        }
        Stop();
        ring_pa_     = (command.words[kOffAddrMsw] << kHalfBits) | command.words[kOffAddrLsw];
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
        next_frame_tick_ += kAacFrameSamples;
        Rearm();
    }

    void WritePacket() {
        const std::vector<uint8_t> frame = SilentFrame();
        auto&          mem  = emu_.Get<EmulatedMemory>();
        const uint32_t slot = ring_pa_ + (write_count_ % ring_slots_) * kPacketSlotBytes;
        mem.WriteHalf(slot + kOffFrameCountLsw, static_cast<uint16_t>(frame_count_ & kHalfMask));
        mem.WriteHalf(slot + kOffFrameCountMsw, static_cast<uint16_t>(frame_count_ >> kHalfBits));
        mem.WriteHalf(slot + kOffFrameLength, static_cast<uint16_t>(frame.size()));
        mem.WriteHalf(slot + kOffErasedPcm, 0u);
        mem.CopyIn(slot + kOffFrameData, frame.data(), frame.size());
        ++write_count_;
        if (write_count_ % intm_count_ == 0u) {
            emu_.Get<Msm8255Adsp>().PostMessage(
                slot_.module, kMsgUpPacketReady, kMsm8255AdspWidth16,
                {write_count_ & kHalfMask, write_count_ >> kHalfBits, read_count_ & kHalfMask, read_count_ >> kHalfBits});
        }
    }

    std::vector<uint8_t> SilentFrame() const {
        MsbBitWriter bits;
        if (stereo_mode_ == kStereoModeStereo) {
            bits.Put(kAacSyntaxCpe, 3u);
            bits.Put(kAacElementTag, 4u);
            bits.Put(0u, 1u);
            SilentChannel(bits);
            SilentChannel(bits);
        } else {
            bits.Put(kAacSyntaxSce, 3u);
            bits.Put(kAacElementTag, 4u);
            SilentChannel(bits);
        }
        bits.Put(kAacSyntaxEnd, 3u);
        bits.AlignWithZeros();
        return bits.Bytes();
    }

    static void SilentChannel(MsbBitWriter& bits) {
        bits.Put(kAacSilentGlobalGain, 8u);
        bits.Put(0u, 1u);
        bits.Put(kAacOnlyLongSequence, 2u);
        bits.Put(0u, 1u);
        bits.Put(0u, 6u);
        bits.Put(0u, 1u);
        bits.Put(0u, 1u);
        bits.Put(0u, 1u);
        bits.Put(0u, 1u);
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
    uint32_t                stereo_mode_ = kStereoModeMono;
    bool                    recording_   = false;
    uint64_t                next_frame_tick_ = 0u;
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
