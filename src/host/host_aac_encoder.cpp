#include "host_aac_encoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
}

namespace cerfcore {

struct HostAacEncoder::State {
    AVCodecContext* ctx      = nullptr;
    AVFrame*        frame    = nullptr;
    AVPacket*       packet   = nullptr;
    SwrContext*     swr      = nullptr;
    uint32_t        channels = 0;

    ~State() {
        swr_free(&swr);
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&ctx);
    }
};

HostAacEncoder::HostAacEncoder() = default;
HostAacEncoder::~HostAacEncoder() = default;

bool HostAacEncoder::Open(uint32_t sample_rate, uint32_t channels, uint32_t bit_rate) {
    Close();
    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (codec == nullptr) return false;
    auto s = std::make_unique<State>();
    s->ctx    = avcodec_alloc_context3(codec);
    s->frame  = av_frame_alloc();
    s->packet = av_packet_alloc();
    if (s->ctx == nullptr || s->frame == nullptr || s->packet == nullptr) return false;
    s->channels           = channels;
    s->ctx->sample_fmt    = AV_SAMPLE_FMT_FLTP;
    s->ctx->sample_rate   = static_cast<int>(sample_rate);
    s->ctx->bit_rate      = bit_rate;
    s->ctx->profile       = AV_PROFILE_AAC_LOW;
    s->ctx->time_base     = AVRational{1, static_cast<int>(sample_rate)};
    av_channel_layout_default(&s->ctx->ch_layout, static_cast<int>(channels));
    if (avcodec_open2(s->ctx, codec, nullptr) < 0) return false;
    s->frame->nb_samples  = s->ctx->frame_size;
    s->frame->format      = s->ctx->sample_fmt;
    s->frame->sample_rate = s->ctx->sample_rate;
    if (av_channel_layout_copy(&s->frame->ch_layout, &s->ctx->ch_layout) < 0 || av_frame_get_buffer(s->frame, 0) < 0) {
        return false;
    }
    if (swr_alloc_set_opts2(&s->swr, &s->ctx->ch_layout, AV_SAMPLE_FMT_FLTP, s->ctx->sample_rate,
                            &s->ctx->ch_layout, AV_SAMPLE_FMT_S16, s->ctx->sample_rate, 0, nullptr) < 0 ||
        swr_init(s->swr) < 0) {
        return false;
    }
    state_ = std::move(s);
    return true;
}

void HostAacEncoder::Close() { state_.reset(); }

bool HostAacEncoder::IsOpen() const { return state_ != nullptr; }

uint32_t HostAacEncoder::FrameSamples() const { return static_cast<uint32_t>(state_->ctx->frame_size); }

uint32_t HostAacEncoder::PrimingFrames() const {
    const auto frame = static_cast<uint32_t>(state_->ctx->frame_size);
    return (static_cast<uint32_t>(state_->ctx->initial_padding) + frame - 1u) / frame + 1u;
}

bool HostAacEncoder::Encode(const int16_t* interleaved, std::vector<std::vector<uint8_t>>& packets) {
    State& s = *state_;
    if (av_frame_make_writable(s.frame) < 0) return false;
    const uint8_t* src = reinterpret_cast<const uint8_t*>(interleaved);
    if (swr_convert(s.swr, s.frame->data, s.frame->nb_samples, &src, s.frame->nb_samples) != s.frame->nb_samples) {
        return false;
    }
    if (avcodec_send_frame(s.ctx, s.frame) < 0) return false;
    for (;;) {
        const int rc = avcodec_receive_packet(s.ctx, s.packet);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) return true;
        if (rc < 0) return false;
        packets.emplace_back(s.packet->data, s.packet->data + s.packet->size);
        av_packet_unref(s.packet);
    }
}

}
