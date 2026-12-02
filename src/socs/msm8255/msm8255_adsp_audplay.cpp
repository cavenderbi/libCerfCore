#include "msm8255_adec_framing.h"
#include "msm8255_adsp.h"
#include "msm8255_adsp_adec_format.h"
#include "msm8255_adsp_host_pcm.h"
#include "msm8255_adsp_image.h"
#include "msm8255_adsp_streams.h"
#include "msm8255_adsp_task.h"
#include "msm8255_audio_mixer.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/state/state_stream.h>
#include "../../core/deferred_jobs.h"
#include "../../host/host_audio_decoder.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint32_t kOffCmdId = 0u;

constexpr uint32_t kCmdDataAvail     = 0x0000u;
constexpr uint32_t kCmdHpcmBufCfg    = 0x0003u;
constexpr uint32_t kCmdBufferRefresh = 0x0004u;
constexpr uint32_t kCmdDataAvailNt2  = 0x0005u;
constexpr uint32_t kCmdOutportFlush  = 0x0006u;
constexpr uint32_t kOffDecoderId     = 1u;
constexpr uint32_t kOffBufPtr        = 2u;
constexpr uint32_t kOffBufWords      = 3u;
constexpr uint32_t kOffPartition     = 4u;
constexpr uint32_t kOffWritePtr      = 5u;
constexpr uint32_t kTunnelDecoderId  = 0u;
constexpr uint32_t kPartition        = 0u;
constexpr uint32_t kBytesPerWord     = 2u;

constexpr uint32_t kMetaFieldMask  = 0xFFFF0000u;
constexpr uint32_t kMetaWordsMask  = 0x0000FFFFu;
constexpr uint32_t kInMetaMinBytes = 12u;
constexpr size_t   kInMetaTsAt     = 2u;
constexpr size_t   kInMetaFlagsAt  = 10u;
constexpr uint16_t kInMetaEos      = 0x0001u;

constexpr uint32_t kMsgNeedsData      = 0x0001u;
constexpr uint32_t kNeedsDataWords    = 12u;
constexpr uint32_t kOffNeedsBytesHigh = 10u;
constexpr uint32_t kOffNeedsBytesLow  = 11u;

constexpr uint32_t kAudppMsgStatus  = 0x0001u;
constexpr uint32_t kAudppStatusEos  = 0x0005u;
constexpr uint32_t kAudppReasonNone = 0x0000u;
constexpr uint32_t kOffInputRate    = 4u;

constexpr uint64_t kRequestLeadFrames = Msm8255AudioMixer::kRateHz / 5u;
constexpr size_t   kReplayMinBuffers  = 2u;
constexpr size_t   kReplayWindowBytes = 65536u;
constexpr uint32_t kHalfWords         = 32u;

class Msm8255AdspAudplay : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetSocId() == SocId::Msm8255;
    }

    void OnReady() override {
        adsp_     = &emu_.Get<Msm8255Adsp>();
        streams_  = &emu_.Get<Msm8255AdspStreams>();
        mixer_    = &emu_.Get<Msm8255AudioMixer>();
        host_pcm_ = &emu_.Get<Msm8255AdspHostPcm>();
        memory_   = &emu_.Get<EmulatedMemory>();
        for (uint32_t i = 0; i < Msm8255AdspStreams::kCount; ++i) {
            tasks_[i].owner  = this;
            tasks_[i].stream = i;
            adsp_->RegisterTask(&tasks_[i]);
        }
        streams_->RegisterChangeListener([this](uint32_t stream) { StreamChanged(tasks_[stream]); });
        streams_->RegisterFlushListener([this](uint32_t stream) { Flush(tasks_[stream]); });
        host_pcm_->RegisterDrainedListener([this](uint32_t stream) { Service(tasks_[stream]); });
        mixer_->RegisterPlayedListener([this](uint32_t stream, uint64_t frames) { Played(tasks_[stream], frames); });
        mixer_->RegisterTickListener([this] {
            for (Decoder& d : tasks_) Service(d);
        });
    }

private:
    struct Decoder : Msm8255AdspTask {
        Msm8255AdspAudplay* owner  = nullptr;
        uint32_t            stream = 0;

        HostAudioDecoder                  decoder;
        Msm8255AdecFraming                framing;
        std::vector<std::vector<uint8_t>> packets;
        std::vector<uint8_t>              bytes;
        std::vector<int16_t>              pcm;
        std::vector<HostAudioSpan>        spans;
        int64_t                           input_pts = HostAudioDecoder::kNoPts;
        std::vector<uint8_t>              history;
        std::vector<uint32_t>             history_lengths;
        std::vector<uint32_t>             history_pending;
        bool                              want        = false;
        bool                              eos_pending = false;
        uint64_t                          consumed    = 0;
        uint64_t                          played      = 0;

        uint32_t Module() const override { return kMsm8255AdspAudPlayModules[stream]; }
        void Command(const Msm8255AdspCommand& command) override { owner->Command(*this, command); }
        void Reset() override { owner->Close(*this); }
        void EnableChanged(bool) override { owner->StreamChanged(*this); }
        void SaveState(StateWriter& w) override { owner->Save(*this, w); }
        void RestoreState(StateReader& r) override { owner->Restore(*this, r); }
        void PostRestore() override { owner->Reopen(*this); }
    };

    void Command(Decoder& d, const Msm8255AdspCommand& command) {
        switch (command.words[kOffCmdId]) {
        case kCmdDataAvail:     TunnelData(d, command); return;
        case kCmdDataAvailNt2:  NonTunnelData(d, command); return;
        case kCmdHpcmBufCfg:    host_pcm_->Configure(d.stream, command); return;
        case kCmdBufferRefresh: host_pcm_->Refresh(d.stream, command); return;
        case kCmdOutportFlush:  host_pcm_->FlushOutput(d.stream); return;
        default:
            emu_.Get<Fatal>().Die("msm8255 adsp audplay: command 0x%08X for stream %u on queue %u is not modeled",
                                  command.words[kOffCmdId], d.stream, command.queue);
        }
    }

    bool Ftrt(const Decoder& d) const { return streams_->Stream(d.stream).routing == kMsm8255AdspRouteFtrt; }

    void TunnelData(Decoder& d, const Msm8255AdspCommand& command) {
        const uint32_t phys  = command.words[kOffBufPtr];
        const uint32_t words = command.words[kOffBufWords];
        if (!d.decoder.IsOpen() || Ftrt(d) || command.words[kOffDecoderId] != kTunnelDecoderId ||
            command.words[kOffPartition] != kPartition) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audplay: data for stream %u (decoder id 0x%08X, %u words at 0x%08X, partition %u) is not modeled",
                d.stream, command.words[kOffDecoderId], words, phys, command.words[kOffPartition]);
        }
        if (words == 0u) {
            LOG(SocIis, "msm8255 adsp audplay: stream %u end of stream after %llu bytes\n", d.stream,
                static_cast<unsigned long long>(d.consumed));
            EndOfStream(d, HostAudioDecoder::kNoPts);
            Service(d);
            return;
        }
        Consume(d, ReadInput(d, phys, words * kBytesPerWord), words * kBytesPerWord);
        d.want = true;
        Service(d);
    }

    void NonTunnelData(Decoder& d, const Msm8255AdspCommand& command) {
        const uint32_t id    = command.words[kOffDecoderId];
        const uint32_t phys  = command.words[kOffBufPtr];
        const uint32_t total = command.words[kOffBufWords] * kBytesPerWord;
        const uint32_t meta  = (id & kMetaWordsMask) * kBytesPerWord;
        if (!d.decoder.IsOpen() || !Ftrt(d) || (id & kMetaFieldMask) != kMetaFieldMask || meta < kInMetaMinBytes ||
            meta > total || command.words[kOffPartition] != kPartition || command.words[kOffWritePtr] != 0u) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audplay: NT2 data for stream %u (decoder id 0x%08X, %u bytes at 0x%08X, partition %u, "
                "write ptr 0x%08X) is not modeled",
                d.stream, id, total, phys, command.words[kOffPartition], command.words[kOffWritePtr]);
        }
        const uint8_t* bytes = ReadInput(d, phys, total);
        const int64_t  pts   = static_cast<int64_t>(cerf::le::U64(bytes + kInMetaTsAt));
        const bool     eos   = (cerf::le::U16(bytes + kInMetaFlagsAt) & kInMetaEos) != 0u;
        if (total > meta) {
            d.input_pts = pts;
            Consume(d, bytes + meta, total - meta);
        }
        if (eos) {
            LOG(SocIis, "msm8255 adsp audplay: stream %u non-tunnel end of stream after %llu bytes\n", d.stream,
                static_cast<unsigned long long>(d.consumed));
            EndOfStream(d, pts);
        }
        d.want = true;
        Service(d);
    }

    const uint8_t* ReadInput(Decoder& d, uint32_t phys, uint32_t length) {
        d.bytes.resize(length);
        if (memory_->TryCopyOut(phys, d.bytes.data(), length) != length) {
            emu_.Get<Fatal>().Die("msm8255 adsp audplay: the %u-byte buffer at PA 0x%08X for stream %u is not in guest memory",
                                  length, phys, d.stream);
        }
        return d.bytes.data();
    }

    void Consume(Decoder& d, const uint8_t* data, uint32_t length) {
        d.pcm.clear();
        d.spans.clear();
        DecodeBuffer(d, data, length);
        if (d.consumed == 0u) {
            LOG(SocIis, "msm8255 adsp audplay: stream %u first buffer of %u bytes decoded to %zu samples\n", d.stream,
                length, d.pcm.size());
        }
        d.consumed += length;
        streams_->AddPlayed(d.stream, 0u, length);
        Output(d);
    }

    void Output(Decoder& d) {
        if (d.pcm.empty()) return;
        if (!Ftrt(d)) {
            mixer_->Queue(d.stream, d.pcm);
            return;
        }
        const Msm8255AdecStreamInfo info = Msm8255AdecDecodedInfo(
            streams_->Stream(d.stream), d.decoder.OutputRate(), d.decoder.OutputChannels(), d.decoder.AacExtension());
        host_pcm_->Deliver(d.stream, info, d.decoder.OutputRate(), d.decoder.OutputChannels(), d.pcm, d.spans);
    }

    void DecodeBuffer(Decoder& d, const uint8_t* data, uint32_t length) {
        d.packets.clear();
        if (const std::optional<Msm8255AdecFramingError> e = d.framing.Push(data, length, d.packets)) {
            uint8_t head[8] = {};
            std::memcpy(head, data, std::min<size_t>(length, sizeof(head)));
            emu_.Get<Fatal>().Die("msm8255 adsp audplay: stream %u %s buffer of %u bytes (%02X%02X%02X%02X %02X%02X%02X%02X): "
                                  "framing result %u",
                                  d.stream, e->framing, length, head[0], head[1], head[2], head[3], head[4], head[5],
                                  head[6], head[7], e->code);
        }
        DecodePackets(d);
    }

    void Remember(Decoder& d, const uint8_t* data, uint32_t length) {
        d.history.insert(d.history.end(), data, data + length);
        d.history_lengths.push_back(length);
        d.history_pending.push_back(static_cast<uint32_t>(d.decoder.PendingBytes()));
        while (d.history_lengths.size() > kReplayMinBuffers) {
            const uint32_t first = d.history_lengths.front();
            const uint32_t tail  = d.history_pending.front();
            if (d.history.size() - (first - tail) < kReplayWindowBytes) break;
            d.history.erase(d.history.begin(), d.history.begin() + (first - tail));
            if (tail == 0u) {
                d.history_lengths.erase(d.history_lengths.begin());
                d.history_pending.erase(d.history_pending.begin());
            } else if (tail == first) {
                d.history_lengths[1] += tail;
                d.history_lengths.erase(d.history_lengths.begin());
                d.history_pending.erase(d.history_pending.begin());
            } else {
                d.history_lengths.front() = tail;
            }
        }
    }

    void Forget(Decoder& d) {
        d.history.clear();
        d.history_lengths.clear();
        d.history_pending.clear();
    }

    void Replay(Decoder& d) {
        size_t at = 0;
        for (const uint32_t length : d.history_lengths) {
            Feed(d, d.history.data() + at, length);
            d.pcm.clear();
            d.spans.clear();
            at += length;
        }
    }

    void DecodePackets(Decoder& d) {
        for (const std::vector<uint8_t>& packet : d.packets) DecodeBytes(d, packet.data(), packet.size());
    }

    void DecodeBytes(Decoder& d, const uint8_t* data, size_t length) {
        Feed(d, data, length);
        Remember(d, data, static_cast<uint32_t>(length));
    }

    void Feed(Decoder& d, const uint8_t* data, size_t length) {
        const HostAudioDecoder::Result r =
            d.decoder.Decode(data, length, d.pcm, d.input_pts, Ftrt(d) ? &d.spans : nullptr);
        d.input_pts = HostAudioDecoder::kNoPts;
        if (r != HostAudioDecoder::Result::kOk) {
            emu_.Get<Fatal>().Die("msm8255 adsp audplay: stream %u type %u, %zu bytes: decoder result %u", d.stream,
                                  streams_->Stream(d.stream).type, length, static_cast<uint32_t>(r));
        }
    }

    void EndOfStream(Decoder& d, int64_t pts) {
        d.pcm.clear();
        d.spans.clear();
        d.packets.clear();
        d.framing.Finish(d.packets);
        DecodePackets(d);
        const HostAudioDecoder::Result r = d.decoder.Finish(d.pcm, Ftrt(d) ? &d.spans : nullptr);
        if (r != HostAudioDecoder::Result::kOk) {
            emu_.Get<Fatal>().Die("msm8255 adsp audplay: stream %u type %u end of stream: decoder result %u", d.stream,
                                  streams_->Stream(d.stream).type, static_cast<uint32_t>(r));
        }
        Forget(d);
        Output(d);
        if (Ftrt(d)) {
            host_pcm_->EndOfStream(d.stream, pts);
        } else {
            d.eos_pending = true;
        }
    }

    void Service(Decoder& d) {
        if (!d.decoder.IsOpen()) return;
        if (Ftrt(d)) {
            if (d.want && host_pcm_->Drained(d.stream)) RequestData(d);
            return;
        }
        const uint64_t unplayed = mixer_->Unplayed(d.stream);
        if (d.eos_pending) {
            if (unplayed != 0u) return;
            d.eos_pending = false;
            LOG(SocIis, "msm8255 adsp audplay: stream %u played %llu frames to its end\n", d.stream,
                static_cast<unsigned long long>(d.played));
            adsp_->PostMessage(kMsm8255AdspModuleAudPp, kAudppMsgStatus, kMsm8255AdspWidth16,
                               {d.stream, kAudppStatusEos, kAudppReasonNone});
            return;
        }
        if (!d.want || unplayed >= kRequestLeadFrames) return;
        RequestData(d);
    }

    void RequestData(Decoder& d) {
        d.want = false;
        std::vector<uint32_t> payload(kNeedsDataWords, 0u);
        payload[kOffNeedsBytesHigh] = static_cast<uint32_t>(d.consumed >> kHalfWords);
        payload[kOffNeedsBytesLow]  = static_cast<uint32_t>(d.consumed);
        adsp_->PostMessage(d.Module(), kMsgNeedsData, kMsm8255AdspWidth32, payload);
    }

    void Played(Decoder& d, uint64_t frames) {
        const uint64_t rate   = streams_->Stream(d.stream).params[kOffInputRate];
        const uint64_t before = d.played * rate / Msm8255AudioMixer::kRateHz;
        d.played += frames;
        streams_->AddPlayed(d.stream, d.played * rate / Msm8255AudioMixer::kRateHz - before, 0u);
    }

    bool Runs(const Decoder& d) const {
        const Msm8255AdspStream& s = streams_->Stream(d.stream);
        return s.enabled && s.configured && adsp_->ModuleEnabled(d.Module());
    }

    void StreamChanged(Decoder& d) {
        if (!Runs(d)) {
            Close(d);
            return;
        }
        if (!d.decoder.IsOpen()) {
            Open(d);
            d.want = true;
            Service(d);
        }
        mixer_->Wake();
    }

    void Open(Decoder& d, bool reset_framers = true) {
        const Msm8255AdspStream&       s      = streams_->Stream(d.stream);
        std::optional<HostAudioFormat> format = Msm8255AdecFormat(s);
        if (!format) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audplay: decoder type %u on stream %u with parameter words %04X %04X %04X %04X is not modeled",
                s.type, d.stream, s.params[5], s.params[6], s.params[7], s.params[8]);
        }
        format->native_output = Ftrt(d);
        if (!d.decoder.Open(*format)) {
            emu_.Get<Fatal>().Die("msm8255 adsp audplay: the host decoder for type %u on stream %u does not open",
                                  s.type, d.stream);
        }
        if (!d.framing.Configure(s, format->block_align, reset_framers)) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audplay: decoder type %u on stream %u has no framing: parameter words 4 %04X, 6 %04X, 12 %04X, 13 %04X",
                s.type, d.stream, s.params[4], s.params[6], s.params[12], s.params[13]);
        }
        LOG(SocIis,"msm8255 adsp audplay: stream %u decodes type %u at %u Hz, %u channels, packet %u bytes\n",
            d.stream, s.type, format->sample_rate, format->channels, format->block_align);
    }

    void Close(Decoder& d) {
        d.decoder.Close();
        d.framing.Off();
        Forget(d);
        mixer_->Drop(d.stream);
        host_pcm_->Drop(d.stream);
        d.want        = false;
        d.eos_pending = false;
        d.consumed    = 0;
        d.played      = 0;
    }

    void Flush(Decoder& d) {
        if (!d.decoder.IsOpen()) return;
        d.decoder.Flush();
        d.framing.Clear();
        Forget(d);
        mixer_->Drop(d.stream);
        host_pcm_->Drop(d.stream);
        d.eos_pending = false;
        d.want        = true;
        Service(d);
    }

    void Save(const Decoder& d, StateWriter& w) {
        w.Write<uint32_t>("audplay_want", d.want ? 1u : 0u);
        w.Write<uint32_t>("audplay_eos_pending", d.eos_pending ? 1u : 0u);
        w.Write<uint64_t>("audplay_consumed", d.consumed);
        w.Write<uint64_t>("audplay_played", d.played);
        w.Write<uint64_t>("audplay_history_buffers", d.history_lengths.size());
        w.WriteBytes("audplay_history_lengths", d.history_lengths.data(), d.history_lengths.size() * sizeof(uint32_t));
        w.WriteBytes("audplay_history_pending", d.history_pending.data(), d.history_pending.size() * sizeof(uint32_t));
        w.Write<uint64_t>("audplay_history_bytes", d.history.size());
        w.WriteBytes("audplay_history", d.history.data(), d.history.size());
        d.framing.SaveState(w);
    }

    void Restore(Decoder& d, StateReader& r) {
        uint32_t want        = 0;
        uint32_t eos_pending = 0;
        r.Read("audplay_want", want);
        r.Read("audplay_eos_pending", eos_pending);
        r.Read("audplay_consumed", d.consumed);
        r.Read("audplay_played", d.played);
        uint64_t buffers = 0;
        uint64_t bytes   = 0;
        r.Read("audplay_history_buffers", buffers);
        d.history_lengths.resize(static_cast<size_t>(buffers));
        r.ReadBytes("audplay_history_lengths", d.history_lengths.data(), d.history_lengths.size() * sizeof(uint32_t));
        d.history_pending.resize(static_cast<size_t>(buffers));
        r.ReadBytes("audplay_history_pending", d.history_pending.data(), d.history_pending.size() * sizeof(uint32_t));
        r.Read("audplay_history_bytes", bytes);
        d.history.resize(static_cast<size_t>(bytes));
        r.ReadBytes("audplay_history", d.history.data(), d.history.size());
        d.framing.RestoreState(r);
        d.want        = want != 0u;
        d.eos_pending = eos_pending != 0u;
    }

    void Reopen(Decoder& d) {
        d.decoder.Close();
        d.framing.Off();
        if (!Runs(d)) return;
        Open(d, false);
        Replay(d);
        emu_.Get<DeferredJobs>().PostToGuestThread([this, stream = d.stream] { Service(tasks_[stream]); });
    }

    Msm8255Adsp*        adsp_    = nullptr;
    Msm8255AdspStreams* streams_ = nullptr;
    Msm8255AudioMixer*  mixer_   = nullptr;
    Msm8255AdspHostPcm* host_pcm_ = nullptr;
    EmulatedMemory*     memory_  = nullptr;

    std::array<Decoder, Msm8255AdspStreams::kCount> tasks_{};
};

}

REGISTER_SERVICE(Msm8255AdspAudplay);

}
