#include "paced_wave_out.h"

#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace cerfcore {

namespace {

constexpr double kConvertHeadroom = 1.25;

}

void PacedWaveOut::Start(Fatal& fatal, InstanceThreads& threads, AudioOutputs* outputs, const char* log_tag,
                         uint32_t rate_hz, uint16_t channels, uint16_t bits) {
    fatal_   = &fatal;
    log_tag_ = log_tag;
    fmt_rate_.store(rate_hz, std::memory_order_release);
    fmt_channels_.store(channels, std::memory_order_release);
    fmt_bits_.store(bits, std::memory_order_release);
    if (outputs == nullptr) return;
    has_output_ = true;
    sink_.Start(
        fatal, threads, outputs->CreateOutput(log_tag),
        [this] {
            std::unique_lock<std::mutex> lk(audio_mutex_);
            OpenDevice(lk);
        },
        [this](uint32_t command) { OnCommand(command); },
        [this](uint32_t slot) { OnBlockDone(slot); },
        log_tag);
}

void PacedWaveOut::Stop() { sink_.Stop(); }

void PacedWaveOut::SetFormat(uint32_t rate_hz, uint16_t channels, uint16_t bits) {
    if (rate_hz == fmt_rate_.load(std::memory_order_acquire) &&
        channels == fmt_channels_.load(std::memory_order_acquire) &&
        bits == fmt_bits_.load(std::memory_order_acquire)) {
        return;
    }
    EndStreamBlock();
    std::lock_guard<std::mutex> lk(audio_mutex_);
    fmt_rate_.store(rate_hz, std::memory_order_release);
    fmt_channels_.store(channels, std::memory_order_release);
    fmt_bits_.store(bits, std::memory_order_release);
    rate_match_.ResetHistory();
}

void PacedWaveOut::OpenDevice(std::unique_lock<std::mutex>& lk) {
    lk.unlock();
    sink_.EnsureFormat(kDeviceRateHz, kDeviceChannels, kDeviceBits, false);
    lk.lock();
    device_set_ = true;
    ++device_epoch_;
    position_valid_ = false;
    LOG(Periph, "[%s] device format %u Hz x %u ch x %u bit open=%d\n",
        log_tag_, kDeviceRateHz, kDeviceChannels, kDeviceBits, sink_.IsOpen() ? 1 : 0);
    FlushPendingBlockLocked();
}

bool PacedWaveOut::HasFreeSlotLocked() const {
    for (uint32_t i = 0; i < kSlots; ++i)
        if (!slot_busy_[i] && slot_stale_[i] == 0u) return true;
    return false;
}

void PacedWaveOut::FlushPendingBlockLocked() {
    while (!priming_ && device_set_ && pending_count_ != 0 && HasFreeSlotLocked()) {
        PlayLocked(pending_buffer_[pending_head_], pending_length_[pending_head_]);
        pending_head_ = (pending_head_ + 1u) % kPending;
        --pending_count_;
    }
}

void PacedWaveOut::PlayLocked(const uint8_t* bytes, uint32_t length) {
    uint32_t slot = kSlots;
    for (uint32_t i = 0; i < kSlots; ++i)
        if (!slot_busy_[i] && slot_stale_[i] == 0u) { slot = i; break; }
    if (slot == kSlots) {
        fatal_->Die("[%s] no free slot with %u outstanding", log_tag_, outstanding_);
    }

    std::memcpy(buffers_[slot], bytes, length);
    slot_length_[slot] = length;

    sink_.Play(slot, buffers_[slot], length);
    slot_busy_[slot]    = true;
    ++outstanding_;
}

bool PacedWaveOut::ReleaseSlotLocked(uint32_t slot) {
    if (!slot_busy_[slot]) return false;
    slot_busy_[slot] = false;
    --outstanding_;
    return true;
}

void PacedWaveOut::OnCommand(uint32_t command) {
    if (command != kCommandFlushPending) return;
    std::lock_guard<std::mutex> lk(audio_mutex_);
    FlushPendingBlockLocked();
}

void PacedWaveOut::OnBlockDone(uint32_t slot) {
    std::lock_guard<std::mutex> lk(audio_mutex_);
    if (slot != WaveOutSink::kNoSlot) {
        if (slot_stale_[slot] != 0u) {
            --slot_stale_[slot];
        } else if (ReleaseSlotLocked(slot) && output_active_.load(std::memory_order_acquire)) {
            RefreshPositionLocked();
            if (device_started_ && !finished_ && outstanding_ == 0 && pending_count_ == 0)
                ++starved_;
            if (!device_started_) {
                device_started_ = true;
                rate_match_.DeviceStarted();
            }
        }
    }
    FlushPendingBlockLocked();
}

void PacedWaveOut::BeginAudioOut() {
    if (!has_output_) return;
    std::lock_guard<std::mutex> lk(audio_mutex_);
    rate_match_.Restart();
    device_started_ = false;
    starved_        = 0;
    priming_        = outstanding_ == 0 && pending_count_ == 0;
    finished_       = false;
    stream_bytes_   = 0;
    stage_frames_   = 0;
    output_active_.store(true, std::memory_order_release);
}

void PacedWaveOut::FinishAudioOut() {
    EndStreamBlock();
    std::lock_guard<std::mutex> lk(audio_mutex_);
    if (output_active_.load(std::memory_order_acquire)) FlushStageLocked();
    finished_ = true;
    if (!priming_) return;
    priming_ = false;
    LOG(Periph, "[%s] stream ended before the set point, %u blocks queued\n",
        log_tag_, pending_count_);
    sink_.PostCommand(kCommandFlushPending);
}

void PacedWaveOut::StopAudioOut() {
    std::lock_guard<std::mutex> lk(audio_mutex_);
    output_active_.store(false, std::memory_order_release);
    device_started_ = false;
    priming_        = false;
    finished_       = false;
    ++device_epoch_;
    position_valid_ = false;
    pending_head_  = 0;
    pending_count_ = 0;
    stream_bytes_  = 0;
    stage_frames_  = 0;
    sink_.Reset();
    for (uint32_t i = 0; i < kSlots; ++i) {
        if (slot_busy_[i]) ++slot_stale_[i];
        slot_busy_[i] = false;
    }
    outstanding_ = 0;
}

void PacedWaveOut::SpliceOverDroppedLocked(const uint8_t* dropped, uint32_t length) {
    constexpr uint32_t kFadeFrames = 128;
    const uint32_t last   = (pending_head_ + pending_count_ - 1u) % kPending;
    uint8_t*       tail   = pending_buffer_[last];
    const uint32_t frames = std::min({ pending_length_[last] / kDeviceFrameBytes,
                                       length / kDeviceFrameBytes, kFadeFrames });
    uint8_t*       a = tail + pending_length_[last] - frames * kDeviceFrameBytes;
    const uint8_t* b = dropped + length - frames * kDeviceFrameBytes;
    for (uint32_t f = 0; f < frames; ++f) {
        const int32_t w_b = static_cast<int32_t>(f + 1);
        const int32_t w_a = static_cast<int32_t>(frames) - static_cast<int32_t>(f) - 1;
        const int32_t sum = static_cast<int32_t>(frames);
        for (uint32_t c = 0; c < kDeviceChannels; ++c) {
            const uint32_t off = f * kDeviceFrameBytes + c * 2u;
            int16_t sa, sb;
            std::memcpy(&sa, a + off, 2);
            std::memcpy(&sb, b + off, 2);
            const int16_t mix = static_cast<int16_t>((sa * w_a + sb * w_b) / sum);
            std::memcpy(a + off, &mix, 2);
        }
    }
}

uint32_t PacedWaveOut::QueuedBytesLocked() const {
    uint32_t bytes = 0;
    for (uint32_t i = 0; i < kSlots; ++i)
        if (slot_busy_[i]) bytes += slot_length_[i];
    for (uint32_t i = 0; i < pending_count_; ++i)
        bytes += pending_length_[(pending_head_ + i) % kPending];
    return bytes;
}

bool PacedWaveOut::ConvertLocked(const uint8_t* bytes, uint32_t length) {
    const uint32_t bits  = fmt_bits_.load(std::memory_order_relaxed);
    const uint32_t chans = fmt_channels_.load(std::memory_order_relaxed);
    const uint32_t rate  = fmt_rate_.load(std::memory_order_relaxed);
    if (rate == 0u) return false;
    if (bits != 16 || chans == 0 || chans > DynamicRateResampler::kMaxChannels) {
        fatal_->Die("[%s] rate match on an unmodeled stream: %u ch x %u bit", log_tag_, chans, bits);
    }
    const uint32_t frame     = chans * 2u;
    const uint32_t in_frames = length / frame;
    std::memcpy(rate_in_, bytes, static_cast<size_t>(in_frames) * frame);
    const double   nominal  = static_cast<double>(kDeviceRateHz) / static_cast<double>(rate);
    const double   capacity = static_cast<double>(kSlots + kPending) * kDeviceBlockFrames;
    const uint32_t chunk    = std::max<uint32_t>(
        1u, static_cast<uint32_t>(static_cast<double>(kConvertFrames) / (nominal * kConvertHeadroom)));
    set_point_frames_ = capacity / 2.0;
    bool queued = true;
    for (uint32_t done = 0; done < in_frames;) {
        const uint32_t n = std::min(chunk, in_frames - done);
        if (rate_match_.CountBlock()) rate_match_.Sample(DevicePositionLocked());
        const double   fill = static_cast<double>(QueuedBytesLocked()) / kDeviceFrameBytes + stage_frames_;
        const uint32_t produced =
            rate_match_.Process(rate_in_ + static_cast<size_t>(done) * chans, n, chans, nominal, fill, capacity,
                                rate_out_, kConvertFrames);
        if (produced == UINT32_MAX) {
            fatal_->Die("[%s] rate match output of a %u-frame chunk overflows %u frames",
                        log_tag_, n, kConvertFrames);
        }
        queued = StageFramesLocked(rate_out_, produced, chans) && queued;
        done += n;
    }
    double ratio = 0.0;
    if (rate_match_.TakeEstimate(&ratio)) {
        LOG(Periph, "[%s] rate match %.5f, queue %.0f of %.0f frames, starved %u, unfed %u\n",
            log_tag_, ratio, static_cast<double>(QueuedBytesLocked()) / kDeviceFrameBytes, capacity, starved_,
            unfed_total_);
        starved_ = 0;
    }
    return queued;
}

bool PacedWaveOut::StageFramesLocked(const int16_t* frames, uint32_t count, uint32_t channels) {
    bool queued = true;
    for (uint32_t f = 0; f < count; ++f) {
        const int16_t* src = frames + static_cast<size_t>(f) * channels;
        int16_t*       dst = stage_ + static_cast<size_t>(stage_frames_) * kDeviceChannels;
        dst[0] = src[0];
        dst[1] = channels == 1u ? src[0] : src[1];
        if (++stage_frames_ == kDeviceBlockFrames) queued = FlushStageLocked() && queued;
    }
    return queued;
}

bool PacedWaveOut::FlushStageLocked() {
    if (stage_frames_ == 0u) return true;
    const uint32_t length = stage_frames_ * kDeviceFrameBytes;
    stage_frames_ = 0;
    return QueueDeviceBlockLocked(reinterpret_cast<const uint8_t*>(stage_), length);
}

bool PacedWaveOut::QueueDeviceBlockLocked(const uint8_t* bytes, uint32_t length) {
    if (priming_ || !device_set_ || pending_count_ != 0 || !HasFreeSlotLocked()) {
        if (pending_count_ == kPending) {
            SpliceOverDroppedLocked(bytes, length);
            LOG(Periph, "[%s] dropped a %u-byte block: pending stash full (%u) with %u outstanding\n",
                log_tag_, length, pending_count_, outstanding_);
            return false;
        }
        const uint32_t slot = (pending_head_ + pending_count_) % kPending;
        std::memcpy(pending_buffer_[slot], bytes, length);
        pending_length_[slot] = length;
        ++pending_count_;
        if (priming_ && static_cast<double>(QueuedBytesLocked()) / kDeviceFrameBytes >= set_point_frames_) {
            priming_ = false;
            LOG(Periph, "[%s] device starts at the set point, %u blocks queued\n",
                log_tag_, pending_count_);
            sink_.PostCommand(kCommandFlushPending);
        }
        return true;
    }

    ++unfed_total_;
    PlayLocked(bytes, length);
    return true;
}

DevicePosition PacedWaveOut::DevicePositionLocked() const {
    DevicePosition p;
    p.valid   = position_valid_;
    p.samples = position_;
    p.wall_s  = position_wall_s_;
    p.epoch   = device_epoch_;
    p.unfed   = position_unfed_;
    p.rate_hz = device_set_ ? kDeviceRateHz : 0u;
    return p;
}

void PacedWaveOut::RefreshPositionLocked() {
    if (pending_count_ == 0) ++unfed_total_;
    position_unfed_ = unfed_total_;
    position_valid_ = false;
    uint32_t samples    = 0;
    uint32_t generation = 0;
    const bool sampled  = sink_.SamplePosition(samples, generation);
    if (generation != sink_generation_) {
        sink_generation_ = generation;
        ++device_epoch_;
    }
    if (!sampled) return;
    position_        = samples;
    position_wall_s_ = std::chrono::duration<double>(
                           std::chrono::steady_clock::now().time_since_epoch()).count();
    position_valid_  = true;
}

uint32_t PacedWaveOut::StreamFrameBytes() const {
    return AudioFormat{0u, fmt_channels_.load(std::memory_order_acquire), fmt_bits_.load(std::memory_order_acquire)}
        .FrameBytes();
}

uint32_t PacedWaveOut::StreamBlockBytes() const {
    const uint32_t frame  = StreamFrameBytes();
    const uint64_t rate   = fmt_rate_.load(std::memory_order_acquire);
    const uint32_t frames = std::max<uint32_t>(1u, static_cast<uint32_t>(rate * kHostBlockFrames / kHostBlockRateHz));
    return std::min(frames, kMaxBlock / frame) * frame;
}

uint32_t PacedWaveOut::QueueOutputInHostBlocks(const void* host_bytes, uint32_t length) {
    const uint32_t rate  = fmt_rate_.load(std::memory_order_acquire);
    const uint32_t frame = StreamFrameBytes();
    if (rate == 0u || frame == 0u || length % frame != 0u) {
        fatal_->Die("[%s] %u bytes queued in host blocks of a %u Hz, %u-byte-frame format",
                    log_tag_, length, rate, frame);
    }
    const uint32_t block  = StreamBlockBytes();
    const uint8_t* bytes  = static_cast<const uint8_t*>(host_bytes);
    uint32_t       queued = 0;
    while (length != 0u) {
        if (stream_bytes_ == 0u && length >= block) {
            QueueOutput(bytes, block);
            ++queued;
            bytes  += block;
            length -= block;
            continue;
        }
        const uint32_t n = std::min(block - stream_bytes_, length);
        std::memcpy(stream_ + stream_bytes_, bytes, n);
        stream_bytes_ += n;
        bytes         += n;
        length        -= n;
        if (stream_bytes_ == block) {
            stream_bytes_ = 0;
            QueueOutput(stream_, block);
            ++queued;
        }
    }
    return queued;
}

void PacedWaveOut::EndStreamBlock() {
    if (stream_bytes_ == 0u) return;
    const uint32_t block = StreamBlockBytes();
    std::memset(stream_ + stream_bytes_, 0, block - stream_bytes_);
    stream_bytes_ = 0;
    QueueOutput(stream_, block);
}

bool PacedWaveOut::QueueOutput(const void* host_bytes, uint32_t length) {
    if (length == 0) return false;
    if (length > kMaxBlock) length = kMaxBlock;

    std::lock_guard<std::mutex> lk(audio_mutex_);
    if (!output_active_.load(std::memory_order_acquire)) return false;
    return ConvertLocked(static_cast<const uint8_t*>(host_bytes), length);
}

}
