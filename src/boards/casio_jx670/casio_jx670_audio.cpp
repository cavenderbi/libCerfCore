#include "casio_jx670_audio.h"

#include "casio_jx670_capture.h"
#include "casio_jx670_dma_block.h"
#include "casio_jx670_rate_ladder.h"
#include "casio_jx670_speaker.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/host/audio_format.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <iterator>

namespace cerfcore {

void CasioJx670Audio::Init(CerfEmulator& emu,
                                     std::function<void()> on_irq_change) {
    emu_ = &emu;
    on_irq_change_ = std::move(on_irq_change);
    clock_ = &emu.Get<GuestCycleClock>();
    timeline_.Init(*clock_, clock_->Add([this] { OnBlockEnd(); }));
    clock_->RegisterRateListener([this] { OnRateChange(); });
    auto& reset = emu.Get<GuestCpuReset>();
    reset.RegisterResetListener([this](ResetLineKind) { OnResetLine(); });
    reset.RegisterResetReleaseListener([this] { on_irq_change_(); });
    speaker_ = &emu.Get<CasioJx670Speaker>();
    mic_     = &emu.Get<CasioJx670Capture>();
    ladder_  = &emu.Get<CasioJx670RateLadder>();
    dma_block_ = &emu.Get<CasioJx670DmaBlock>();
}

void CasioJx670Audio::OnResetLine() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        timeline_.Reset();
        reg_880_ = reg_884_ = reg_888_ = reg_890_ = reg_898_ = reg_8A0_ = 0u;
        reg_8C4_ = reg_8C8_ = reg_8CC_ = 0u;
        std::fill(std::begin(desc_), std::end(desc_), 0u);
        rate_hz_  = 0u;
        channels_ = 0u;
        capture_  = false;
    }
    status_8A8_.store(0u, std::memory_order_release);
    speaker_->Abort();
}

void CasioJx670Audio::SetRateDoubler(bool on) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        rate_doubler_ = on;
    }
    FollowStreamFormat();
}

bool CasioJx670Audio::TryReadHalf(uint32_t off, uint16_t& out) {
    if (off == kOffStatus8A8) {
        out = status_8A8_.exchange(0u, std::memory_order_acq_rel);
        on_irq_change_();
        return true;
    }
    std::lock_guard<std::mutex> lk(mtx_);
    switch (off) {
        case kOffCtrl880:   out = static_cast<uint16_t>(reg_880_); return true;
        case kOffEnable884:
            out = static_cast<uint16_t>(
                reg_884_ | (timeline_.Queued() != 0u ? kEnableBusyBit : 0u));
            return true;
        case kOffFormat888: out = static_cast<uint16_t>(reg_888_); return true;
        case kOffLatch8A0:  out = static_cast<uint16_t>(reg_8A0_); return true;
        default: return false;
    }
}

bool CasioJx670Audio::TryWriteHalf(uint32_t off, uint16_t value) {
    const auto merge = [value](uint32_t& reg) { reg = (reg & 0xFFFF0000u) | value; };
    if (off == kOffLatch8A0) { OnLatchWrite(value, 0xFFFF0000u); return true; }
    if (off == kOffCtrl880 || off == kOffFormat888) {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            merge(off == kOffCtrl880 ? reg_880_ : reg_888_);
        }
        FollowStreamFormat();
        return true;
    }
    std::lock_guard<std::mutex> lk(mtx_);
    switch (off) {
        case kOffEnable884:
            reg_884_ = (reg_884_ & 0xFFFF0000u) |
                       (value & static_cast<uint16_t>(~kEnableBusyBit));
            return true;
        case kOffAckL8C8:   merge(reg_8C8_); return true;
        case kOffAckR8CC:   merge(reg_8CC_); return true;
        default: return false;
    }
}

bool CasioJx670Audio::TryReadWord(uint32_t off, uint32_t& out) {
    std::lock_guard<std::mutex> lk(mtx_);
    switch (off) {
        case kOffCtrl880:   out = reg_880_; return true;
        case kOffEnable884:
            out = reg_884_ | (timeline_.Queued() != 0u ? kEnableBusyBit : 0u);
            return true;
        case kOffFormat888: out = reg_888_; return true;
        case kOffChan890:   out = reg_890_; return true;
        case kOffStrobe898: out = reg_898_; return true;
        case kOffLatch8A0:  out = reg_8A0_; return true;
        case kOffGate8C4:   out = reg_8C4_; return true;
        default: return false;
    }
}

bool CasioJx670Audio::TryWriteWord(uint32_t off, uint32_t value) {
    if (off >= kOffDescLo && off <= kOffDescHi && (off & 3u) == 0u) {
        const uint32_t index = (off - kOffDescLo) / 4u;
        bool refill = false;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            desc_[index] = value;
            refill = index == kDescNextEnd && timeline_.Queued() == 1u;
        }
        if (refill) QueueDescriptor(kDescNextStart);
        return true;
    }
    switch (off) {
        case kOffChan890:   OnChannelWrite(value); return true;
        case kOffLatch8A0:  OnLatchWrite(value, 0u); return true;
        case kOffCtrl880:
        case kOffFormat888:
            {
                std::lock_guard<std::mutex> lk(mtx_);
                (off == kOffCtrl880 ? reg_880_ : reg_888_) = value;
            }
            FollowStreamFormat();
            return true;
        default: break;
    }
    std::lock_guard<std::mutex> lk(mtx_);
    switch (off) {
        case kOffStrobe898:
            if (value > 1u) {
                emu_->Get<Fatal>().Die("EM-500 audio 0x0898 write 0x%08X outside the "
                                       "loc_F618CC / sub_F622D4 / loc_F61EAC set", value);
            }
            reg_898_ = value;
            return true;
        case kOffEnable884: reg_884_ = value & ~kEnableBusyBit; return true;
        case kOffGate8C4:   reg_8C4_ = value; return true;
        case kOffAckL8C8:   reg_8C8_ = value; return true;
        case kOffAckR8CC:   reg_8CC_ = value; return true;
        default: return false;
    }
}

void CasioJx670Audio::OnLatchWrite(uint32_t value, uint32_t keep_mask) {
    bool     started = false;
    bool     drained = false;
    uint32_t chan    = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        const bool was = Running();
        reg_8A0_ = (reg_8A0_ & keep_mask) | (value & ~keep_mask);
        started = !was && Running();
        drained = was && !Running() && timeline_.Queued() == 0u && !capture_;
        chan    = reg_890_;
    }
    if (started && (chan & (kChanPlay | kChanCapture)) == 0u) {
        emu_->Get<Fatal>().Die("EM-500 audio: 0x08A0 start with 0x0890 = 0x%08X (playback not "
                               "enabled); not modeled", chan);
    }
    if (drained) speaker_->Finish();
    if (started) StartStream();
}

void CasioJx670Audio::OnChannelWrite(uint32_t value) {
    if ((value & kChanPlay) != 0u && (value & kChanCapture) != 0u) {
        emu_->Get<Fatal>().Die("EM-500 audio: 0x0890 write 0x%08X enables playback and capture "
                               "together", value);
    }
    bool aborted = false;
    bool capture = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        const uint32_t active = capture_ ? kChanCapture : kChanPlay;
        aborted  = timeline_.Queued() != 0u && (reg_890_ & active) != 0u &&
                   (value & active) == 0u;
        reg_890_ = value;
        if (aborted) timeline_.Abort();
        capture = capture_;
    }
    if (aborted && !capture) speaker_->Abort();
}

void CasioJx670Audio::FollowStreamFormat() {
    uint32_t select = 0, stream_rate = 0;
    uint16_t channels = 0, stream_channels = 0;
    bool     doubler = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (timeline_.Queued() == 0u) return;
        select          = reg_880_ & kRateSelectMask;
        doubler         = rate_doubler_;
        channels        = Channels();
        stream_rate     = rate_hz_;
        stream_channels = channels_;
    }
    const uint32_t rate = ladder_->RequireRate(select, doubler);
    if (rate == stream_rate && channels == stream_channels) return;
    bool capture = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (timeline_.Queued() == 0u) return;
        LOG(Periph, "[Em500Audio] %u Hz x %u ch stream retimed to %u Hz x %u ch with %u blocks "
                    "in flight\n", rate_hz_, channels_, rate, channels, timeline_.Queued());
        const uint32_t old_frame_bytes = FrameBytes();
        rate_hz_  = rate;
        channels_ = channels;
        timeline_.Retime(rate_hz_, old_frame_bytes, FrameBytes());
        capture = capture_;
    }
    if (capture) {
        mic_->Request(rate);
        return;
    }
    speaker_->Abort();
    RestartHostOutput();
}

uint32_t CasioJx670Audio::FrameBytes() const {
    if (capture_) return CasioJx670Capture::kFrameBytes;
    return AudioFormat{0u, channels_, kBitsPerSample}.FrameBytes();
}

void CasioJx670Audio::StartStream() {
    uint32_t select      = 0;
    bool     doubler     = false;
    uint32_t in_flight   = 0;
    bool     was_capture = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        select      = reg_880_ & kRateSelectMask;
        doubler     = rate_doubler_;
        in_flight   = timeline_.Queued();
        was_capture = capture_;
    }
    if (in_flight != 0u) {
        LOG(Periph, "[Em500Audio] stream start with %u blocks in flight restarts the engine\n",
            in_flight);
        if (!was_capture) speaker_->Abort();
    }
    const uint32_t rate = ladder_->RequireRate(select, doubler);
    uint16_t channels = 0;
    bool     capture = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        rate_hz_     = rate;
        channels_    = Channels();
        capture_     = !PlayEnabled() && CaptureEnabled();
        timeline_.Start(rate_hz_);
        channels = channels_;
        capture  = capture_;
    }
    if (capture) {
        mic_->Request(rate);
        mic_->Clear();
    } else {
        speaker_->SetFormat(rate, channels, kBitsPerSample);
        speaker_->Begin();
    }
    QueueDescriptor(kDescCurStart);
    QueueDescriptor(kDescNextStart);
}

void CasioJx670Audio::QueueDescriptor(uint32_t start_index) {
    uint32_t start_va = 0;
    uint32_t end_va = 0;
    uint32_t frame_bytes = 0;
    uint32_t rate_hz = 0;
    uint16_t channels = 0;
    bool     capture = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!Running() || !Streaming()) return;
        start_va = desc_[start_index];
        end_va = desc_[start_index + 1u];
        frame_bytes = FrameBytes();
        rate_hz = rate_hz_;
        channels = channels_;
        capture = capture_;
    }
    const uint32_t length = dma_block_->RequireBlock(start_va, end_va, rate_hz, channels, capture);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        timeline_.Push(start_va, length, frame_bytes);
    }
    if (!capture) speaker_->QueueBlock(start_va, length);
}

void CasioJx670Audio::OnRateChange() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (rate_hz_ == 0u) return;
    timeline_.OnClockRate(rate_hz_);
}

void CasioJx670Audio::RestartHostOutput() {
    CasioJx670BlockTimeline::Block pending[CasioJx670BlockTimeline::kMaxQueued] = {};
    uint32_t count = 0, rate = 0;
    uint16_t channels = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        count    = timeline_.Pending(pending, FrameBytes());
        rate     = rate_hz_;
        channels = channels_;
    }
    speaker_->SetFormat(rate, channels, kBitsPerSample);
    speaker_->Begin();
    for (uint32_t i = 0; i < count; ++i) speaker_->QueueBlock(pending[i].va, pending[i].length);
}

void CasioJx670Audio::OnBlockEnd() {
    bool  drained = false;
    bool  stopped = false;
    CasioJx670BlockTimeline::Block captured;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        const CasioJx670BlockTimeline::Block head = timeline_.Pop();
        if (capture_) captured = head;
        desc_[kDescCurStart] = desc_[kDescNextStart];
        desc_[kDescCurEnd] = desc_[kDescNextEnd];
        const bool empty = timeline_.Queued() == 0u;
        stopped = empty && Running();
        drained = empty && !Running() && !capture_;
    }
    if (captured.length != 0u) mic_->WriteBlock(captured.va, captured.length);
    if (stopped) status_8A8_.store(kStatusStopped, std::memory_order_release);
    else status_8A8_.fetch_or(kStatusBlockDone, std::memory_order_acq_rel);
    on_irq_change_();
    if (drained) speaker_->Finish();
}

void CasioJx670Audio::SaveState(StateWriter& w) const {
    std::lock_guard<std::mutex> lk(mtx_);
    w.Write("reg_880", reg_880_);
    w.Write("reg_884", reg_884_);
    w.Write("reg_888", reg_888_);
    w.Write("reg_890", reg_890_);
    w.Write("reg_898", reg_898_);
    w.Write("reg_8A0", reg_8A0_);
    for (uint32_t v : desc_) w.Write("desc", v);
    w.Write("reg_8C4", reg_8C4_);
    w.Write("reg_8C8", reg_8C8_);
    w.Write("reg_8CC", reg_8CC_);
    w.Write<uint8_t>("rate_doubler", rate_doubler_ ? 1u : 0u);
    w.Write("status_8A8", status_8A8_.load(std::memory_order_acquire));
    w.Write("stream_rate", rate_hz_);
    w.Write("stream_channels", channels_);
    w.Write<uint8_t>("stream_capture", capture_ ? 1u : 0u);
    timeline_.SaveState(w, rate_hz_ != 0u);
}

void CasioJx670Audio::RestoreState(StateReader& r) {
    speaker_->Abort();
    mic_->Clear();
    std::lock_guard<std::mutex> lk(mtx_);
    r.Read("reg_880", reg_880_);
    r.Read("reg_884", reg_884_);
    r.Read("reg_888", reg_888_);
    r.Read("reg_890", reg_890_);
    r.Read("reg_898", reg_898_);
    r.Read("reg_8A0", reg_8A0_);
    for (uint32_t& v : desc_) r.Read("desc", v);
    r.Read("reg_8C4", reg_8C4_);
    r.Read("reg_8C8", reg_8C8_);
    r.Read("reg_8CC", reg_8CC_);
    uint8_t doubler = 0;
    r.Read("rate_doubler", doubler);
    rate_doubler_ = doubler != 0;
    uint16_t status = 0;
    r.Read("status_8A8", status);
    status_8A8_.store(status, std::memory_order_release);
    r.Read("stream_rate", rate_hz_);
    r.Read("stream_channels", channels_);
    uint8_t capture = 0;
    r.Read("stream_capture", capture);
    capture_ = capture != 0;
    timeline_.RestoreState(r, rate_hz_);
}

void CasioJx670Audio::PostRestore() {
    bool     capture = false;
    uint32_t rate    = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (timeline_.Queued() == 0u && !Running()) return;
        capture = capture_;
        rate    = rate_hz_;
    }
    if (capture) {
        mic_->Request(rate);
        return;
    }
    RestartHostOutput();
}

}
