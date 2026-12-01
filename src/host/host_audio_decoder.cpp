#include "host_audio_decoder.h"
#include "ffmpeg_codec_config.h"

#include <cerfcore/core/log.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libswresample/swresample.h>
}

#include <cstring>

namespace cerfcore {

namespace {

static_assert(HostAudioDecoder::kNoPts == AV_NOPTS_VALUE);

AVCodecID CodecId(HostAudioCodec codec) {
    switch (codec) {
    case HostAudioCodec::kPcmS16le: return AV_CODEC_ID_PCM_S16LE;
    case HostAudioCodec::kWmaV2:    return AV_CODEC_ID_WMAV2;
    case HostAudioCodec::kWmaPro:   return AV_CODEC_ID_WMAPRO;
    case HostAudioCodec::kMp3:      return AV_CODEC_ID_MP3;
    case HostAudioCodec::kAac:      return AV_CODEC_ID_AAC;
    case HostAudioCodec::kAacLatm:  return AV_CODEC_ID_AAC_LATM;
    case HostAudioCodec::kAmrNb:    return AV_CODEC_ID_AMR_NB;
    case HostAudioCodec::kAmrWb:    return AV_CODEC_ID_AMR_WB;
    case HostAudioCodec::kQcelp:    return AV_CODEC_ID_QCELP;
    case HostAudioCodec::kEvrc:     return AV_CODEC_ID_EVRC;
    }
    return AV_CODEC_ID_NONE;
}

}

struct HostAudioDecoder::State {
    AVCodecContext*       ctx        = nullptr;
    AVCodecParserContext* parser     = nullptr;
    SwrContext*           swr        = nullptr;
    AVPacket*             packet     = nullptr;
    AVFrame*              frame      = nullptr;
    std::vector<uint8_t>  pending;
    int                   codec_id   = AV_CODEC_ID_NONE;
    int                   swr_rate   = 0;
    int                   swr_format = AV_SAMPLE_FMT_NONE;
    AVChannelLayout       swr_layout{};
    uint32_t              out_rate     = HostAudioDecoder::kOutRateHz;
    uint32_t              out_channels = HostAudioDecoder::kOutChannels;

    ~State() {
        av_channel_layout_uninit(&swr_layout);
        swr_free(&swr);
        if (parser != nullptr) av_parser_close(parser);
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&ctx);
    }
};

HostAudioDecoder::HostAudioDecoder() = default;
HostAudioDecoder::~HostAudioDecoder() = default;

bool HostAudioDecoder::Open(const HostAudioFormat& format) {
    Close();
    format_     = format;
    configured_ = true;
    if (format_.block_align_from_first_packet) return true;
    if (OpenCodec(format_.block_align)) return true;
    Close();
    return false;
}

void HostAudioDecoder::Close() {
    state_.reset();
    configured_ = false;
}

bool HostAudioDecoder::IsOpen() const { return configured_; }

size_t HostAudioDecoder::PendingBytes() const {
    if (state_ == nullptr) return 0u;
    if (state_->parser != nullptr)
        return static_cast<size_t>(state_->parser->cur_offset - state_->parser->next_frame_offset);
    return state_->pending.size();
}

bool HostAudioDecoder::OpenCodec(uint32_t block_align) {
    const AVCodec* codec = avcodec_find_decoder(CodecId(format_.codec));
    if (codec == nullptr) return false;
    auto s = std::make_unique<State>();
    s->ctx    = avcodec_alloc_context3(codec);
    s->packet = av_packet_alloc();
    s->frame  = av_frame_alloc();
    if (s->ctx == nullptr || s->packet == nullptr || s->frame == nullptr) return false;
    s->ctx->sample_rate = static_cast<int>(format_.sample_rate);
    s->ctx->block_align = static_cast<int>(block_align);
    s->ctx->bit_rate    = format_.bit_rate;
    av_channel_layout_default(&s->ctx->ch_layout, static_cast<int>(format_.channels));
    if (!SetFfmpegCodecConfig(s->ctx, format_.extradata) || avcodec_open2(s->ctx, codec, nullptr) < 0) return false;
    s->codec_id = static_cast<int>(codec->id);
    if (format_.framing == HostAudioFraming::kParser) {
        s->parser = av_parser_init(s->codec_id);
        if (s->parser == nullptr) return false;
    }
    format_.block_align = block_align;
    state_              = std::move(s);
    return true;
}

HostAudioDecoder::Result HostAudioDecoder::Decode(const uint8_t* bytes, size_t length, std::vector<int16_t>& out,
                                                  int64_t pts, std::vector<HostAudioSpan>* spans) {
    if (state_ == nullptr && !OpenCodec(static_cast<uint32_t>(length))) return Result::kDecoderFailed;
    State& s = *state_;
    switch (format_.framing) {
    case HostAudioFraming::kParser:
        while (length > 0u) {
            uint8_t* data = nullptr;
            int      size = 0;
            const int used = av_parser_parse2(s.parser, s.ctx, &data, &size, bytes, static_cast<int>(length),
                                              pts, AV_NOPTS_VALUE, 0);
            if (used < 0) return Result::kDecoderFailed;
            bytes += used;
            length -= static_cast<size_t>(used);
            if (size > 0) {
                const Result r = DecodePacket(data, static_cast<size_t>(size), s.parser->pts, out, spans);
                if (r != Result::kOk) return r;
            }
        }
        return Result::kOk;
    case HostAudioFraming::kPacketPerBuffer:
        if (format_.block_align_from_first_packet && length != format_.block_align) return Result::kPacketSizeChanged;
        return DecodePacket(bytes, length, pts, out, spans);
    case HostAudioFraming::kFixedPackets:
    case HostAudioFraming::kRateBytePackets: {
        const size_t fresh_from = s.pending.size();
        s.pending.insert(s.pending.end(), bytes, bytes + length);
        return DecodePending(fresh_from, pts, out, spans);
    }
    }
    return Result::kDecoderFailed;
}

uint32_t HostAudioDecoder::OutputRate() const { return state_ == nullptr ? 0u : state_->out_rate; }

uint32_t HostAudioDecoder::OutputChannels() const { return state_ == nullptr ? 0u : state_->out_channels; }

HostAacExtension HostAudioDecoder::AacExtension() const {
    if (state_ == nullptr || (state_->codec_id != AV_CODEC_ID_AAC && state_->codec_id != AV_CODEC_ID_AAC_LATM)) {
        return HostAacExtension::kNone;
    }
    switch (state_->ctx->profile) {
    case AV_PROFILE_AAC_HE:    return HostAacExtension::kSbr;
    case AV_PROFILE_AAC_HE_V2: return HostAacExtension::kSbrPs;
    default:                   return HostAacExtension::kNone;
    }
}

HostAudioDecoder::Result HostAudioDecoder::DecodePending(size_t fresh_from, int64_t pts, std::vector<int16_t>& out,
                                                         std::vector<HostAudioSpan>* spans) {
    State& s    = *state_;
    size_t used = 0;
    Result r    = Result::kOk;
    while (r == Result::kOk && used < s.pending.size()) {
        const size_t left = s.pending.size() - used;
        size_t       size = format_.block_align;
        if (format_.framing == HostAudioFraming::kRateBytePackets) {
            const uint8_t rate = s.pending[used];
            if (rate >= format_.rate_packet_bytes.size()) {
                r = Result::kBadRateByte;
                break;
            }
            size = format_.rate_packet_bytes[rate];
        } else if (format_.codec == HostAudioCodec::kPcmS16le) {
            size = left - left % format_.block_align;
        }
        if (size == 0u || left < size) break;
        r = DecodePacket(s.pending.data() + used, size, used == fresh_from ? pts : kNoPts, out, spans);
        used += size;
    }
    s.pending.erase(s.pending.begin(), s.pending.begin() + static_cast<std::ptrdiff_t>(used));
    return r;
}

HostAudioDecoder::Result HostAudioDecoder::Finish(std::vector<int16_t>& out, std::vector<HostAudioSpan>* spans) {
    if (state_ == nullptr) return Result::kOk;
    State& s = *state_;
    if (s.parser != nullptr) {
        uint8_t* data = nullptr;
        int      size = 0;
        if (av_parser_parse2(s.parser, s.ctx, &data, &size, nullptr, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0) < 0) {
            return Result::kDecoderFailed;
        }
        if (size > 0) {
            const Result r = DecodePacket(data, static_cast<size_t>(size), s.parser->pts, out, spans);
            if (r != Result::kOk) return r;
        }
    }
    const int rc = avcodec_send_packet(s.ctx, nullptr);
    if (rc < 0 && rc != AVERROR_EOF) return Result::kDecoderFailed;
    Result r = Drain(out, spans);
    if (r == Result::kOk && s.swr != nullptr) {
        const size_t before = out.size();
        r = Resample(nullptr, 0, out);
        if (spans != nullptr && out.size() > before) spans->push_back({kNoPts, (out.size() - before) / s.out_channels});
    }
    Flush();
    return r;
}

void HostAudioDecoder::Flush() {
    if (state_ == nullptr) return;
    State& s = *state_;
    avcodec_flush_buffers(s.ctx);
    s.pending.clear();
    if (s.parser != nullptr) {
        av_parser_close(s.parser);
        s.parser = av_parser_init(s.codec_id);
    }
    swr_free(&s.swr);
}

HostAudioDecoder::Result HostAudioDecoder::DecodePacket(const uint8_t* data, size_t size, int64_t pts,
                                                        std::vector<int16_t>& out, std::vector<HostAudioSpan>* spans) {
    State& s = *state_;
    if (av_new_packet(s.packet, static_cast<int>(size)) < 0) return Result::kDecoderFailed;
    std::memcpy(s.packet->data, data, size);
    s.packet->pts = pts;
    const int rc = avcodec_send_packet(s.ctx, s.packet);
    av_packet_unref(s.packet);
    if (rc == AVERROR_INVALIDDATA) {
        LOG(SocIis, "host audio decoder: codec %d dropped a packet of %zu bytes as invalid data\n",
            static_cast<int>(s.codec_id), size);
    }
    if (rc < 0 && rc != AVERROR_INVALIDDATA && rc != AVERROR(EAGAIN)) return Result::kDecoderFailed;
    return Drain(out, spans);
}

HostAudioDecoder::Result HostAudioDecoder::Drain(std::vector<int16_t>& out, std::vector<HostAudioSpan>* spans) {
    State& s = *state_;
    for (;;) {
        const int rc = avcodec_receive_frame(s.ctx, s.frame);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) return Result::kOk;
        if (rc == AVERROR_INVALIDDATA) {
            LOG(SocIis, "host audio decoder: codec %d dropped a frame as invalid data\n", static_cast<int>(s.codec_id));
            continue;
        }
        if (rc < 0) return Result::kDecoderFailed;
        if (s.swr == nullptr || s.frame->sample_rate != s.swr_rate || s.frame->format != s.swr_format ||
            av_channel_layout_compare(&s.frame->ch_layout, &s.swr_layout) != 0) {
            swr_free(&s.swr);
            AVChannelLayout target = AV_CHANNEL_LAYOUT_STEREO;
            int             rate   = static_cast<int>(kOutRateHz);
            if (format_.native_output) {
                av_channel_layout_default(&target, s.frame->ch_layout.nb_channels);
                rate = s.frame->sample_rate;
            }
            if (swr_alloc_set_opts2(&s.swr, &target, AV_SAMPLE_FMT_S16, rate, &s.frame->ch_layout,
                                    static_cast<AVSampleFormat>(s.frame->format), s.frame->sample_rate, 0,
                                    nullptr) < 0 ||
                swr_init(s.swr) < 0) {
                av_channel_layout_uninit(&target);
                av_frame_unref(s.frame);
                return Result::kDecoderFailed;
            }
            s.out_rate     = static_cast<uint32_t>(rate);
            s.out_channels = static_cast<uint32_t>(target.nb_channels);
            av_channel_layout_uninit(&target);
            s.swr_rate   = s.frame->sample_rate;
            s.swr_format = s.frame->format;
            av_channel_layout_uninit(&s.swr_layout);
            av_channel_layout_copy(&s.swr_layout, &s.frame->ch_layout);
        }
        const size_t  before = out.size();
        const int64_t pts    = s.frame->pts;
        const Result  r      = Resample(s.frame->extended_data, s.frame->nb_samples, out);
        av_frame_unref(s.frame);
        if (r != Result::kOk) return r;
        if (spans != nullptr && out.size() > before) spans->push_back({pts, (out.size() - before) / s.out_channels});
    }
}

HostAudioDecoder::Result HostAudioDecoder::Resample(const uint8_t* const* planes, int samples,
                                                    std::vector<int16_t>& out) {
    State&       s    = *state_;
    const int    room = swr_get_out_samples(s.swr, samples);
    const size_t base = out.size();
    out.resize(base + static_cast<size_t>(room) * s.out_channels);
    uint8_t*  dst = reinterpret_cast<uint8_t*>(out.data() + base);
    const int got = swr_convert(s.swr, &dst, room, const_cast<const uint8_t**>(planes), samples);
    if (got < 0) return Result::kDecoderFailed;
    out.resize(base + static_cast<size_t>(got) * s.out_channels);
    return Result::kOk;
}

}
