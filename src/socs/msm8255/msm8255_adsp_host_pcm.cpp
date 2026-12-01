#include "msm8255_adsp_host_pcm.h"

#include "msm8255_adsp.h"
#include "msm8255_adsp_image.h"
#include "msm8255_adsp_task.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint32_t kOffHpcmConfig     = 1u;
constexpr uint32_t kOffHpcmFeedback   = 2u;
constexpr uint32_t kOffHpcmByteSwap   = 3u;
constexpr uint32_t kOffHpcmMaxBuffers = 4u;
constexpr uint32_t kOffHpcmPartition  = 5u;
constexpr uint32_t kHpcmUpdate        = 0x8000u;
constexpr uint32_t kHpcmEnable        = 0x4000u;
constexpr uint32_t kHpcmEveryBuffer   = 1u;

constexpr uint32_t kOffRefreshBuffers = 1u;
constexpr uint32_t kOffRefreshAddress = 3u;
constexpr uint32_t kOffRefreshLength  = 4u;
constexpr uint32_t kOneBuffer         = 1u;

constexpr uint32_t kMsgStreamInfo      = 0x0003u;
constexpr uint32_t kMsgBufferUpdate    = 0x0004u;
constexpr uint32_t kMsgOutportFlushAck = 0x0005u;
constexpr uint32_t kUnreportedBitRate  = 0u;

constexpr uint32_t kMetaBytes    = 24u;
constexpr size_t   kMetaTsAt     = 2u;
constexpr size_t   kMetaFlagsAt  = 10u;
constexpr uint16_t kMetaEos      = 0x0001u;
constexpr uint32_t kSampleBytes  = 2u;

constexpr int64_t  kMicrosPerSecond = 1000000;

int64_t Duration(uint64_t frames, uint32_t rate) {
    return static_cast<int64_t>((frames * kMicrosPerSecond + rate / 2u) / rate);
}

}

bool Msm8255AdspHostPcm::ShouldRegister() { return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255; }

void Msm8255AdspHostPcm::OnReady() {
    adsp_    = &emu_.Get<Msm8255Adsp>();
    streams_ = &emu_.Get<Msm8255AdspStreams>();
    memory_  = &emu_.Get<EmulatedMemory>();
}

void Msm8255AdspHostPcm::Configure(uint32_t stream, const Msm8255AdspCommand& command) {
    Lane&          lane     = lanes_[stream];
    const uint32_t config   = command.words[kOffHpcmConfig];
    const uint32_t feedback = command.words[kOffHpcmFeedback];
    const uint32_t buffers  = command.words[kOffHpcmMaxBuffers];
    const bool     plain    = command.words[kOffHpcmByteSwap] == 0u && command.words[kOffHpcmPartition] == 0u;
    if (plain && config == (kHpcmUpdate | kHpcmEnable) && feedback == kHpcmEveryBuffer && buffers != 0u) {
        lane.enabled     = true;
        lane.max_buffers = buffers;
        LOG(SocIis, "msm8255 adsp host pcm: stream %u returns PCM in up to %u buffers\n", stream, buffers);
        Pump(stream);
        return;
    }
    if (plain && config == kHpcmUpdate) {
        Clear(lane);
        lane.enabled     = false;
        lane.max_buffers = 0u;
        return;
    }
    emu_.Get<Fatal>().Die("msm8255 adsp host pcm: stream %u HPCM_BUF_CFG %04X freq %u swap %u max %u partition %u",
                          stream, config, feedback, command.words[kOffHpcmByteSwap], buffers,
                          command.words[kOffHpcmPartition]);
}

void Msm8255AdspHostPcm::Refresh(uint32_t stream, const Msm8255AdspCommand& command) {
    Lane&          lane    = lanes_[stream];
    const uint32_t address = command.words[kOffRefreshAddress];
    const uint32_t length  = command.words[kOffRefreshLength];
    const bool     held    = std::any_of(lane.buffers.begin(), lane.buffers.end(),
                                         [&](const OutputBuffer& b) { return b.address == address; });
    if (!lane.enabled || command.words[kOffRefreshBuffers] != kOneBuffer || length < kMetaBytes || held ||
        lane.buffers.size() >= lane.max_buffers) {
        emu_.Get<Fatal>().Die("msm8255 adsp host pcm: stream %u BUFFER_REFRESH of %u buffers, 0x%08X (%u bytes), "
                              "%zu of %u held",
                              stream, command.words[kOffRefreshBuffers], address, length, lane.buffers.size(),
                              lane.max_buffers);
    }
    lane.buffers.push_back({address, length});
    Pump(stream);
}

void Msm8255AdspHostPcm::FlushOutput(uint32_t stream) {
    Lane& lane = lanes_[stream];
    lane.buffers.clear();
    lane.blocks.clear();
    lane.eos_pending = false;
    adsp_->PostMessage(kMsm8255AdspAudPlayModules[stream], kMsgOutportFlushAck, kMsm8255AdspWidth32, {});
    drained_.Call(stream);
}

void Msm8255AdspHostPcm::Deliver(uint32_t stream, const Msm8255AdecStreamInfo& info, uint32_t rate, uint32_t channels,
                                 const std::vector<int16_t>& pcm, const std::vector<HostAudioSpan>& spans) {
    Lane& lane = lanes_[stream];
    if (spans.empty()) return;
    if (!lane.info_sent || lane.info.channels != info.channels || lane.info.sample_rate != info.sample_rate ||
        lane.info.bitstream_info != info.bitstream_info) {
        lane.info      = info;
        lane.info_sent = true;
        PostStreamInfo(stream, streams_->Stream(stream).type);
    }
    size_t at = 0;
    for (const HostAudioSpan& span : spans) {
        Block b;
        b.pts      = span.pts == HostAudioDecoder::kNoPts ? lane.next_pts : span.pts;
        b.rate     = rate;
        b.channels = channels;
        const size_t count = span.frames * channels;
        b.samples.assign(pcm.begin() + static_cast<std::ptrdiff_t>(at),
                         pcm.begin() + static_cast<std::ptrdiff_t>(at + count));
        at += count;
        lane.next_pts = b.pts + Duration(span.frames, rate);
        lane.blocks.push_back(std::move(b));
    }
    Pump(stream);
}

void Msm8255AdspHostPcm::EndOfStream(uint32_t stream, int64_t pts) {
    Lane& lane       = lanes_[stream];
    lane.eos_pending = true;
    lane.eos_pts     = pts;
    Pump(stream);
}

bool Msm8255AdspHostPcm::Drained(uint32_t stream) const {
    const Lane& lane = lanes_[stream];
    return lane.blocks.empty() && !lane.eos_pending;
}

void Msm8255AdspHostPcm::Drop(uint32_t stream) { Clear(lanes_[stream]); }

void Msm8255AdspHostPcm::Reset() {
    for (Lane& lane : lanes_) lane = Lane{};
}

void Msm8255AdspHostPcm::Clear(Lane& lane) {
    lane.buffers.clear();
    lane.blocks.clear();
    lane.info_sent   = false;
    lane.next_pts    = 0;
    lane.eos_pending = false;
    lane.eos_pts     = 0;
}

void Msm8255AdspHostPcm::Pump(uint32_t stream) {
    Lane& lane = lanes_[stream];
    while (!lane.buffers.empty() && (!lane.blocks.empty() || lane.eos_pending)) {
        const OutputBuffer buffer = lane.buffers.front();
        lane.buffers.pop_front();
        Fill(stream, buffer);
    }
    if (Drained(stream)) drained_.Call(stream);
}

void Msm8255AdspHostPcm::Fill(uint32_t stream, const OutputBuffer& buffer) {
    Lane&          lane     = lanes_[stream];
    const int64_t  pts      = lane.blocks.empty() ? lane.eos_pts : lane.blocks.front().pts;
    const uint32_t rate     = lane.blocks.empty() ? 0u : lane.blocks.front().rate;
    const uint32_t channels = lane.blocks.empty() ? 0u : lane.blocks.front().channels;
    staging_.assign(buffer.length, 0u);
    uint32_t used   = kMetaBytes;
    uint64_t frames = 0;
    while (!lane.blocks.empty() && lane.blocks.front().rate == rate && lane.blocks.front().channels == channels) {
        Block&         block      = lane.blocks.front();
        const uint32_t frame_size = block.channels * kSampleBytes;
        const size_t   available  = block.samples.size() / block.channels;
        const size_t   take       = std::min<size_t>((buffer.length - used) / frame_size, available);
        if (take == 0u) break;
        for (size_t i = 0; i < take * block.channels; ++i) {
            cerf::le::Put16(staging_.data() + used + i * kSampleBytes, static_cast<uint16_t>(block.samples[i]));
        }
        used += static_cast<uint32_t>(take * frame_size);
        frames += take;
        if (take == available) {
            lane.blocks.pop_front();
        } else {
            block.samples.erase(block.samples.begin(), block.samples.begin() + static_cast<std::ptrdiff_t>(take * block.channels));
            block.pts += Duration(take, block.rate);
        }
    }
    if (frames == 0u && !lane.blocks.empty()) {
        emu_.Get<Fatal>().Die("msm8255 adsp host pcm: stream %u output buffer of %u bytes holds no %u-channel frame",
                              stream, buffer.length, channels);
    }
    uint16_t flags = 0u;
    if (lane.blocks.empty() && lane.eos_pending) {
        flags            = kMetaEos;
        lane.eos_pending = false;
    }
    cerf::le::Put16(staging_.data(), static_cast<uint16_t>(kMetaBytes));
    cerf::le::Put64(staging_.data() + kMetaTsAt, static_cast<uint64_t>(pts));
    cerf::le::Put16(staging_.data() + kMetaFlagsAt, flags);
    if (memory_->TryCopyIn(buffer.address, staging_.data(), used) != used) {
        emu_.Get<Fatal>().Die("msm8255 adsp host pcm: stream %u output buffer 0x%08X (%u bytes) is not in guest memory",
                              stream, buffer.address, used);
    }
    if (frames != 0u) streams_->AddPlayed(stream, frames, 0u);
    adsp_->PostMessage(kMsm8255AdspAudPlayModules[stream], kMsgBufferUpdate, kMsm8255AdspWidth32,
                       {++lane.write_count, kOneBuffer, buffer.address, used, 0u, 0u});
}

void Msm8255AdspHostPcm::PostStreamInfo(uint32_t stream, uint32_t decoder_type) {
    const Msm8255AdecStreamInfo& info = lanes_[stream].info;
    LOG(SocIis, "msm8255 adsp host pcm: stream %u type %u reports %u Hz, %u channels, bitstream info %u\n", stream,
        decoder_type, info.sample_rate, info.channels, info.bitstream_info);
    adsp_->PostMessage(kMsm8255AdspAudPlayModules[stream], kMsgStreamInfo, kMsm8255AdspWidth32,
                       {decoder_type, info.channels, info.sample_rate, info.bitstream_info, kUnreportedBitRate});
}

void Msm8255AdspHostPcm::SaveState(StateWriter& w) const {
    for (const Lane& lane : lanes_) {
        w.Write<uint32_t>("host_pcm_enabled", lane.enabled ? 1u : 0u);
        w.Write("host_pcm_max_buffers", lane.max_buffers);
        w.Write("host_pcm_write_count", lane.write_count);
        w.Write<uint32_t>("host_pcm_info_sent", lane.info_sent ? 1u : 0u);
        w.Write("host_pcm_info_channels", lane.info.channels);
        w.Write("host_pcm_info_rate", lane.info.sample_rate);
        w.Write("host_pcm_info_bitstream", lane.info.bitstream_info);
        w.Write("host_pcm_next_pts", lane.next_pts);
        w.Write<uint32_t>("host_pcm_eos_pending", lane.eos_pending ? 1u : 0u);
        w.Write("host_pcm_eos_pts", lane.eos_pts);
        w.Write<uint64_t>("host_pcm_buffers", lane.buffers.size());
        for (const OutputBuffer& b : lane.buffers) {
            w.Write("host_pcm_buffer_address", b.address);
            w.Write("host_pcm_buffer_length", b.length);
        }
        w.Write<uint64_t>("host_pcm_blocks", lane.blocks.size());
        for (const Block& b : lane.blocks) {
            w.Write("host_pcm_block_pts", b.pts);
            w.Write("host_pcm_block_rate", b.rate);
            w.Write("host_pcm_block_channels", b.channels);
            w.Write<uint64_t>("host_pcm_block_samples", b.samples.size());
            w.WriteBytes("host_pcm_block_pcm", b.samples.data(), b.samples.size() * sizeof(int16_t));
        }
    }
}

void Msm8255AdspHostPcm::RestoreState(StateReader& r) {
    for (Lane& lane : lanes_) {
        lane = Lane{};
        uint32_t enabled = 0u, info_sent = 0u, eos_pending = 0u;
        r.Read("host_pcm_enabled", enabled);
        r.Read("host_pcm_max_buffers", lane.max_buffers);
        r.Read("host_pcm_write_count", lane.write_count);
        r.Read("host_pcm_info_sent", info_sent);
        r.Read("host_pcm_info_channels", lane.info.channels);
        r.Read("host_pcm_info_rate", lane.info.sample_rate);
        r.Read("host_pcm_info_bitstream", lane.info.bitstream_info);
        r.Read("host_pcm_next_pts", lane.next_pts);
        r.Read("host_pcm_eos_pending", eos_pending);
        r.Read("host_pcm_eos_pts", lane.eos_pts);
        lane.enabled     = enabled != 0u;
        lane.info_sent   = info_sent != 0u;
        lane.eos_pending = eos_pending != 0u;
        uint64_t count = 0u;
        r.Read("host_pcm_buffers", count);
        lane.buffers.resize(static_cast<size_t>(count));
        for (OutputBuffer& b : lane.buffers) {
            r.Read("host_pcm_buffer_address", b.address);
            r.Read("host_pcm_buffer_length", b.length);
        }
        r.Read("host_pcm_blocks", count);
        lane.blocks.resize(static_cast<size_t>(count));
        for (Block& b : lane.blocks) {
            uint64_t samples = 0u;
            r.Read("host_pcm_block_pts", b.pts);
            r.Read("host_pcm_block_rate", b.rate);
            r.Read("host_pcm_block_channels", b.channels);
            r.Read("host_pcm_block_samples", samples);
            b.samples.resize(static_cast<size_t>(samples));
            r.ReadBytes("host_pcm_block_pcm", b.samples.data(), b.samples.size() * sizeof(int16_t));
        }
    }
}

REGISTER_SERVICE(Msm8255AdspHostPcm);

}
