#include "host_video_decoder.h"
#include "ffmpeg_codec_config.h"

#include <cerfcore/core/log.h>

extern "C" {
#include <libavcodec/avcodec.h>
}

#include <cstring>

namespace cerfcore {

namespace {

AVCodecID CodecId(HostVideoCodec codec) {
    switch (codec) {
    case HostVideoCodec::kH264: return AV_CODEC_ID_H264;
    case HostVideoCodec::kMpeg4: return AV_CODEC_ID_MPEG4;
    case HostVideoCodec::kH263: return AV_CODEC_ID_H263;
    case HostVideoCodec::kWmv3: return AV_CODEC_ID_WMV3;
    case HostVideoCodec::kVc1: return AV_CODEC_ID_VC1;
    }
    return AV_CODEC_ID_NONE;
}

HostVideoPictureKind PictureKind(AVPictureType type) {
    if (type == AV_PICTURE_TYPE_B) return HostVideoPictureKind::kBidirectional;
    if (type == AV_PICTURE_TYPE_I || type == AV_PICTURE_TYPE_SI || type == AV_PICTURE_TYPE_BI) {
        return HostVideoPictureKind::kIntra;
    }
    return HostVideoPictureKind::kPredicted;
}

void CopyPlane(const uint8_t* src, int src_stride, uint32_t width, uint32_t height, std::vector<uint8_t>& dst) {
    dst.resize(size_t(width) * height);
    for (uint32_t row = 0; row < height; ++row) {
        std::memcpy(dst.data() + size_t(row) * width, src + ptrdiff_t(row) * src_stride, width);
    }
}

bool ToPicture(const AVFrame* f, HostVideoPicture& pic) {
    if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) return false;
    pic.width  = static_cast<uint32_t>(f->width);
    pic.height = static_cast<uint32_t>(f->height);
    pic.tag    = f->pts;
    pic.kind   = PictureKind(f->pict_type);
    CopyPlane(f->data[0], f->linesize[0], pic.width, pic.height, pic.y);
    CopyPlane(f->data[1], f->linesize[1], pic.ChromaWidth(), pic.ChromaHeight(), pic.cb);
    CopyPlane(f->data[2], f->linesize[2], pic.ChromaWidth(), pic.ChromaHeight(), pic.cr);
    return true;
}

}

struct HostVideoDecoder::State {
    AVCodecContext*       ctx     = nullptr;
    AVPacket*             packet  = nullptr;
    AVFrame*              frame   = nullptr;
    bool                  capture = false;
    std::vector<AVFrame*> captured;

    static int Capture(AVCodecContext* ctx, AVFrame* frame, int flags) {
        const int ret = avcodec_default_get_buffer2(ctx, frame, flags);
        if (ret < 0) return ret;
        AVFrame* copy = av_frame_alloc();
        if (copy == nullptr || av_frame_ref(copy, frame) < 0) {
            av_frame_free(&copy);
            return AVERROR(ENOMEM);
        }
        static_cast<State*>(ctx->opaque)->captured.push_back(copy);
        return 0;
    }

    void ReleaseCaptures() {
        for (AVFrame*& f : captured) av_frame_free(&f);
        captured.clear();
    }

    ~State() {
        ReleaseCaptures();
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&ctx);
    }
};

HostVideoDecoder::HostVideoDecoder()  = default;
HostVideoDecoder::~HostVideoDecoder() = default;

bool HostVideoDecoder::Open(HostVideoCodec codec, const std::vector<uint8_t>& extradata, uint32_t width,
                            uint32_t height, HostVideoOutputOrder order) {
    Close();
    const AVCodec* decoder = avcodec_find_decoder(CodecId(codec));
    if (decoder == nullptr) return false;
    auto state    = std::make_unique<State>();
    state->ctx    = avcodec_alloc_context3(decoder);
    state->packet = av_packet_alloc();
    state->frame  = av_frame_alloc();
    if (state->ctx == nullptr || state->packet == nullptr || state->frame == nullptr) return false;
    state->ctx->thread_count   = 1;
    state->ctx->apply_cropping = 0;
    state->ctx->coded_width    = static_cast<int>(width);
    state->ctx->coded_height   = static_cast<int>(height);
    state->ctx->export_side_data |= AV_CODEC_EXPORT_DATA_FILM_GRAIN;
    state->capture             = order == HostVideoOutputOrder::kDecode && codec == HostVideoCodec::kH264;
    if (state->capture) {
        state->ctx->opaque = state.get();
        state->ctx->get_buffer2 = State::Capture;
    } else if (order == HostVideoOutputOrder::kDecode) {
        state->ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    }
    if (!SetFfmpegCodecConfig(state->ctx, extradata) || avcodec_open2(state->ctx, decoder, nullptr) < 0) return false;
    state_ = std::move(state);
    return true;
}

void HostVideoDecoder::Close() { state_.reset(); }

bool HostVideoDecoder::IsOpen() const { return state_ != nullptr; }

bool HostVideoDecoder::Decode(const uint8_t* bytes, size_t length, int64_t tag, std::vector<HostVideoPicture>& out) {
    if (!state_ || length == 0u || length > size_t(INT32_MAX)) return false;
    const size_t first = state_->captured.size();
    const bool   ok    = SendAndReceive(bytes, length, tag, out);
    KeepLastCapture(first);
    return ok;
}

bool HostVideoDecoder::SendAndReceive(const uint8_t* bytes, size_t length, int64_t tag,
                                      std::vector<HostVideoPicture>& out) {
    av_packet_unref(state_->packet);
    if (av_new_packet(state_->packet, static_cast<int>(length)) < 0) return false;
    std::memcpy(state_->packet->data, bytes, length);
    state_->packet->pts = tag;
    int ret = avcodec_send_packet(state_->ctx, state_->packet);
    if (ret == AVERROR(EAGAIN)) {
        if (!Receive(out)) return false;
        ret = avcodec_send_packet(state_->ctx, state_->packet);
    }
    av_packet_unref(state_->packet);
    if (ret < 0 && ret != AVERROR_INVALIDDATA) return false;
    if (ret == AVERROR_INVALIDDATA) LOG(Periph, "[HostVideoDecoder] packet of %zu bytes is invalid data\n", length);
    return Receive(out);
}

bool HostVideoDecoder::Finish(std::vector<HostVideoPicture>& out) {
    if (!state_) return false;
    const int ret = avcodec_send_packet(state_->ctx, nullptr);
    if (ret < 0 && ret != AVERROR_EOF) return false;
    if (!Receive(out)) return false;
    return TakeDecoded(out);
}

bool HostVideoDecoder::TakeDecoded(std::vector<HostVideoPicture>& out) {
    bool ok = true;
    for (const AVFrame* f : state_->captured) {
        HostVideoPicture pic;
        if (!ToPicture(f, pic)) {
            ok = false;
            continue;
        }
        out.push_back(std::move(pic));
    }
    state_->ReleaseCaptures();
    return ok;
}

void HostVideoDecoder::KeepLastCapture(size_t first) {
    std::vector<AVFrame*>& captured = state_->captured;
    if (captured.size() <= first + 1u) return;
    for (size_t i = first; i + 1u < captured.size(); ++i) av_frame_free(&captured[i]);
    captured.erase(captured.begin() + static_cast<ptrdiff_t>(first), captured.end() - 1);
}

void HostVideoDecoder::Flush() {
    avcodec_flush_buffers(state_->ctx);
    state_->ReleaseCaptures();
}

bool HostVideoDecoder::Receive(std::vector<HostVideoPicture>& out) {
    for (;;) {
        const int ret = avcodec_receive_frame(state_->ctx, state_->frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) return true;
        if (ret < 0) return false;
        HostVideoPicture pic;
        const bool       ok = state_->capture || ToPicture(state_->frame, pic);
        av_frame_unref(state_->frame);
        if (!ok) return false;
        if (!state_->capture) out.push_back(std::move(pic));
    }
}

}
