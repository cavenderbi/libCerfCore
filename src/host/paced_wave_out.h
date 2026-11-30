#pragma once

#include "dynamic_rate_resampler.h"
#include "wave_out_sink.h"

#include <cerfcore/host/audio_outputs.h>

#include <atomic>
#include <cstdint>
#include <mutex>

namespace cerfcore {

class Fatal;
class InstanceThreads;

class PacedWaveOut {
public:
    static constexpr uint32_t kMaxBlock = 0x2000u;

    void Start(Fatal& fatal, InstanceThreads& threads, AudioOutputs* outputs, const char* log_tag, uint32_t rate_hz,
               uint16_t channels, uint16_t bits);
    void Stop();
    void SetFormat(uint32_t rate_hz, uint16_t channels, uint16_t bits);

    void BeginAudioOut();
    bool QueueOutput(const void* host_bytes, uint32_t length);
    uint32_t QueueOutputInHostBlocks(const void* host_bytes, uint32_t length);
    void EndStreamBlock();
    void FinishAudioOut();
    void StopAudioOut();

private:
    void OnCommand(uint32_t command);
    void OnBlockDone(uint32_t slot);
    void OpenDevice(std::unique_lock<std::mutex>& lk);
    bool HasFreeSlotLocked() const;
    void FlushPendingBlockLocked();
    void PlayLocked(const uint8_t* bytes, uint32_t length);
    bool ReleaseSlotLocked(uint32_t slot);
    void SpliceOverDroppedLocked(const uint8_t* dropped, uint32_t length);
    uint32_t QueuedBytesLocked() const;
    bool ConvertLocked(const uint8_t* bytes, uint32_t length);
    bool StageFramesLocked(const int16_t* frames, uint32_t count, uint32_t channels);
    bool QueueDeviceBlockLocked(const uint8_t* bytes, uint32_t length);
    bool FlushStageLocked();
    DevicePosition DevicePositionLocked() const;
    void RefreshPositionLocked();
    uint32_t StreamFrameBytes() const;
    uint32_t StreamBlockBytes() const;

    static constexpr uint32_t kCommandFlushPending = 2;

    static constexpr uint32_t kHostBlockFrames = 512;
    static constexpr uint32_t kHostBlockRateHz = 44100;

    static constexpr uint32_t kDeviceRateHz      = 48000;
    static constexpr uint16_t kDeviceChannels    = 2;
    static constexpr uint16_t kDeviceBits        = 16;
    static constexpr uint32_t kDeviceFrameBytes  = kDeviceChannels * kDeviceBits / 8u;
    static constexpr uint32_t kDeviceBlockFrames = 512;
    static constexpr uint32_t kDeviceBlockBytes  = kDeviceBlockFrames * kDeviceFrameBytes;
    static constexpr uint32_t kConvertFrames     = 8192;

    static constexpr uint32_t kSlots = WaveOutSink::kSlots;

    WaveOutSink           sink_;
    Fatal*                fatal_   = nullptr;
    const char*           log_tag_ = "PacedWaveOut";
    bool                  has_output_ = false;
    uint8_t               buffers_[kSlots][kDeviceBlockBytes] = {};
    uint32_t              slot_length_[kSlots] = {};
    bool                  slot_busy_[kSlots] = {};
    uint32_t              slot_stale_[kSlots] = {};
    uint32_t              outstanding_ = 0;
    static constexpr uint32_t kPending = 56;
    uint8_t               pending_buffer_[kPending][kDeviceBlockBytes] = {};
    uint32_t              pending_length_[kPending] = {};
    uint32_t              pending_head_  = 0;
    uint32_t              pending_count_ = 0;
    uint8_t               stream_[kMaxBlock] = {};
    uint32_t              stream_bytes_ = 0;
    bool                  device_set_ = false;
    std::mutex            audio_mutex_;
    DynamicRateResampler  rate_match_;
    bool                  device_started_ = false;
    bool                  priming_        = false;
    bool                  finished_       = false;
    double                set_point_frames_ = 0.0;
    uint32_t              starved_        = 0;
    uint32_t              device_epoch_   = 0;
    uint32_t              sink_generation_ = 0;
    uint32_t              unfed_total_    = 0;
    bool                  position_valid_ = false;
    uint32_t              position_       = 0;
    double                position_wall_s_ = 0.0;
    uint32_t              position_unfed_ = 0;
    int16_t               rate_in_[kMaxBlock / 2] = {};
    int16_t               rate_out_[kConvertFrames * DynamicRateResampler::kMaxChannels] = {};
    int16_t               stage_[kDeviceBlockFrames * kDeviceChannels] = {};
    uint32_t              stage_frames_ = 0;
    std::atomic<bool>     output_active_{false};
    std::atomic<uint32_t> fmt_rate_{0};
    std::atomic<uint16_t> fmt_channels_{0};
    std::atomic<uint16_t> fmt_bits_{0};
};

}
