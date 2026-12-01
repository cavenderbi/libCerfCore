#include "ffmpeg_codec_config.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/mem.h>
}

#include <cstring>

namespace cerfcore {

bool SetFfmpegCodecConfig(AVCodecContext* ctx, const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return true;
    ctx->extradata = static_cast<uint8_t*>(av_mallocz(bytes.size() + AV_INPUT_BUFFER_PADDING_SIZE));
    if (ctx->extradata == nullptr) return false;
    std::memcpy(ctx->extradata, bytes.data(), bytes.size());
    ctx->extradata_size = static_cast<int>(bytes.size());
    return true;
}

}
