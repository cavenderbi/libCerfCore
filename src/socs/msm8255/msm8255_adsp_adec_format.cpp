#include "msm8255_adsp_adec_format.h"
#include "msm8255_wma_superframes.h"

#include "../../audio/aac_band_layout.h"

#include <cerfcore/core/byte_order.h>

#include <array>

namespace cerfcore {

namespace {

constexpr uint32_t kDecPcm    = 0u;
constexpr uint32_t kDecMp3    = 2u;
constexpr uint32_t kDecWma    = 4u;
constexpr uint32_t kDecAac    = 5u;
constexpr uint32_t kDecQcelp  = 9u;
constexpr uint32_t kDecAmrNb  = 10u;
constexpr uint32_t kDecAmrWb  = 11u;
constexpr uint32_t kDecEvrc   = 12u;
constexpr uint32_t kDecWmaPro = 13u;

constexpr uint32_t kOffRate           = 4u;
constexpr uint32_t kOffSpeechChannels = 5u;

constexpr uint32_t kOffWavStereo = 5u;
constexpr uint32_t kOffWavWidth  = 6u;
constexpr uint32_t kOffWavSign   = 7u;
constexpr uint32_t kWavWidth16   = 1u;
constexpr uint32_t kWavSigned    = 0u;
constexpr uint32_t kWavMono      = 1u;
constexpr uint32_t kWavStereo    = 2u;
constexpr uint32_t kPcmSampleBytes = 2u;

constexpr uint32_t kOffWmaChannels    = 6u;
constexpr uint32_t kOffWmaBytesPerSec = 7u;
constexpr uint32_t kOffWmaRate        = 8u;
constexpr uint32_t kOffWmaEncodeOpts  = 9u;
constexpr size_t   kWmaExtradataBytes = 6u;
constexpr size_t   kWmaEncodeOptsAt   = 4u;
constexpr uint32_t kWmaBitReservoir   = 0x0002u;

constexpr uint32_t kOffAacFormat   = 5u;
constexpr uint32_t kOffAacObject   = 6u;
constexpr uint32_t kOffAacChannels = 13u;
constexpr uint32_t kAacRaw         = 0x0000u;
constexpr uint32_t kAacPseudoRaw   = 0x0001u;
constexpr uint32_t kAacLoas        = 0x0002u;
constexpr uint32_t kAacAdts        = 0xFFFFu;
constexpr uint32_t kAacObjectLc    = 2u;
constexpr uint32_t kAacBitstreamSbr   = 1u;
constexpr uint32_t kAacBitstreamSbrPs = 2u;
constexpr std::array<uint32_t, kAacSamplingIndexes> kAacRates = {
    96000u, 88200u, 64000u, 48000u, 44100u, 32000u, 24000u, 22050u, 16000u, 12000u, 11025u, 8000u, 7350u,
};

constexpr uint32_t kOffProBitsChannels = 6u;
constexpr uint32_t kOffProFormatTag    = 7u;
constexpr uint32_t kOffProBytesPerSec  = 9u;
constexpr uint32_t kOffProPacketBytes  = 10u;
constexpr uint32_t kOffProChannelMask  = 11u;
constexpr uint32_t kOffProEncodeOpts   = 12u;
constexpr uint32_t kWmaProFormatTag    = 0x0162u;
constexpr size_t   kProExtradataBytes  = 18u;
constexpr size_t   kProBitsAt          = 0u;
constexpr size_t   kProChannelMaskAt   = 2u;
constexpr size_t   kProDecodeFlagsAt   = 14u;

constexpr uint32_t kByteBits      = 8u;
constexpr uint32_t kLowByte       = 0xFFu;
constexpr uint32_t kSpeechRateHz  = 8000u;
constexpr uint32_t kWidebandHz    = 16000u;
constexpr uint32_t kMono          = 1u;

constexpr std::array<uint8_t, 5> kQcelpPacketBytes = {1u, 4u, 8u, 17u, 35u};
constexpr std::array<uint8_t, 5> kEvrcPacketBytes  = {1u, 3u, 6u, 11u, 23u};

std::optional<HostAudioFormat> PcmFormat(const Msm8255AdspStream& s) {
    const uint32_t channels = s.params[kOffWavStereo];
    if (s.params[kOffWavWidth] != kWavWidth16 || s.params[kOffWavSign] != kWavSigned ||
        (channels != kWavMono && channels != kWavStereo)) {
        return std::nullopt;
    }
    HostAudioFormat f;
    f.codec       = HostAudioCodec::kPcmS16le;
    f.framing     = HostAudioFraming::kFixedPackets;
    f.sample_rate = s.params[kOffRate];
    f.channels    = channels;
    f.block_align = channels * kPcmSampleBytes;
    return f;
}

std::optional<HostAudioFormat> WmaFormat(const Msm8255AdspStream& s) {
    if (s.params[kOffWmaRate] == 0u || s.params[kOffWmaChannels] == 0u ||
        (s.params[kOffWmaEncodeOpts] & kWmaBitReservoir) == 0u) {
        return std::nullopt;
    }
    HostAudioFormat f;
    f.codec       = HostAudioCodec::kWmaV2;
    f.framing     = HostAudioFraming::kPacketPerBuffer;
    f.block_align_from_first_packet = true;
    f.sample_rate = s.params[kOffWmaRate];
    f.channels    = s.params[kOffWmaChannels];
    f.bit_rate    = s.params[kOffWmaBytesPerSec] * kByteBits;
    f.extradata.assign(kWmaExtradataBytes, 0u);
    cerf::le::Put16(f.extradata.data() + kWmaEncodeOptsAt, static_cast<uint16_t>(s.params[kOffWmaEncodeOpts]));
    return f;
}

std::optional<uint32_t> AacRateIndex(uint32_t rate) {
    for (uint32_t index = 0u; index < kAacRates.size(); ++index) {
        if (kAacRates[index] == rate) return index;
    }
    return std::nullopt;
}

std::optional<HostAudioFormat> AacFormat(const Msm8255AdspStream& s) {
    HostAudioFormat f;
    f.sample_rate = s.params[kOffRate];
    f.channels    = s.params[kOffAacChannels];
    switch (s.params[kOffAacFormat]) {
    case kAacAdts:
        f.codec   = HostAudioCodec::kAac;
        f.framing = HostAudioFraming::kParser;
        return f;
    case kAacLoas:
        f.codec   = HostAudioCodec::kAacLatm;
        f.framing = HostAudioFraming::kParser;
        return f;
    case kAacRaw:
    case kAacPseudoRaw: {
        const std::optional<uint32_t> index = AacRateIndex(f.sample_rate);
        if (!index) return std::nullopt;
        const uint32_t object = s.params[kOffAacObject];
        const uint16_t config = static_cast<uint16_t>((object << 11) | (*index << 7) | (f.channels << 3));
        f.codec   = HostAudioCodec::kAac;
        f.framing = HostAudioFraming::kPacketPerBuffer;
        f.extradata.assign(sizeof(config), 0u);
        cerf::be::Put16(f.extradata.data(), config);
        return f;
    }
    default:
        return std::nullopt;
    }
}

std::optional<HostAudioFormat> WmaProFormat(const Msm8255AdspStream& s) {
    if (s.params[kOffProFormatTag] != kWmaProFormatTag || s.params[kOffProPacketBytes] == 0u) return std::nullopt;
    const uint32_t bits_channels = s.params[kOffProBitsChannels];
    HostAudioFormat f;
    f.codec       = HostAudioCodec::kWmaPro;
    f.framing     = HostAudioFraming::kFixedPackets;
    f.sample_rate = s.params[kOffRate];
    f.channels    = bits_channels >> kByteBits;
    f.block_align = s.params[kOffProPacketBytes];
    f.bit_rate    = s.params[kOffProBytesPerSec] * kByteBits;
    f.extradata.assign(kProExtradataBytes, 0u);
    cerf::le::Put16(f.extradata.data() + kProBitsAt, static_cast<uint16_t>(bits_channels & kLowByte));
    cerf::le::Put32(f.extradata.data() + kProChannelMaskAt, s.params[kOffProChannelMask]);
    cerf::le::Put16(f.extradata.data() + kProDecodeFlagsAt, static_cast<uint16_t>(s.params[kOffProEncodeOpts]));
    return f;
}

std::optional<HostAudioFormat> SpeechFormat(const Msm8255AdspStream& s, HostAudioCodec codec,
                                            HostAudioFraming framing, uint32_t rate) {
    if (s.params[kOffRate] != rate || s.params[kOffSpeechChannels] != kMono) return std::nullopt;
    HostAudioFormat f;
    f.codec       = codec;
    f.framing     = framing;
    f.sample_rate = rate;
    f.channels    = kMono;
    return f;
}

std::optional<HostAudioFormat> RateByteFormat(const Msm8255AdspStream& s, HostAudioCodec codec,
                                              const std::array<uint8_t, 5>& sizes) {
    std::optional<HostAudioFormat> f = SpeechFormat(s, codec, HostAudioFraming::kRateBytePackets, kSpeechRateHz);
    if (f) f->rate_packet_bytes = sizes;
    return f;
}

}

std::optional<HostAudioFormat> Msm8255AdecFormat(const Msm8255AdspStream& stream) {
    switch (stream.type) {
    case kDecPcm:    return PcmFormat(stream);
    case kDecMp3: {
        HostAudioFormat f;
        f.codec       = HostAudioCodec::kMp3;
        f.framing     = HostAudioFraming::kParser;
        f.sample_rate = stream.params[kOffRate];
        return f;
    }
    case kDecWma:    return WmaFormat(stream);
    case kDecAac:    return AacFormat(stream);
    case kDecQcelp:  return RateByteFormat(stream, HostAudioCodec::kQcelp, kQcelpPacketBytes);
    case kDecAmrNb:  return SpeechFormat(stream, HostAudioCodec::kAmrNb, HostAudioFraming::kParser, kSpeechRateHz);
    case kDecAmrWb:  return SpeechFormat(stream, HostAudioCodec::kAmrWb, HostAudioFraming::kParser, kWidebandHz);
    case kDecEvrc:   return RateByteFormat(stream, HostAudioCodec::kEvrc, kEvrcPacketBytes);
    case kDecWmaPro: return WmaProFormat(stream);
    default:         return std::nullopt;
    }
}

Msm8255AdecStreamInfo Msm8255AdecDecodedInfo(const Msm8255AdspStream& stream, uint32_t out_rate,
                                             uint32_t out_channels, HostAacExtension extension) {
    Msm8255AdecStreamInfo info;
    info.channels    = out_channels;
    info.sample_rate = out_rate;
    if (stream.type != kDecAac || extension == HostAacExtension::kNone) return info;
    info.sample_rate    = out_rate / 2u;
    info.bitstream_info = kAacBitstreamSbr;
    if (extension == HostAacExtension::kSbrPs) {
        info.channels       = out_channels / 2u;
        info.bitstream_info = kAacBitstreamSbrPs;
    }
    return info;
}

std::optional<uint32_t> Msm8255WmaProDecodeFlags(const Msm8255AdspStream& stream) {
    if (stream.type != kDecWmaPro) return std::nullopt;
    return stream.params[kOffProEncodeOpts];
}

std::optional<uint32_t> Msm8255WmaOffsetFieldBits(const Msm8255AdspStream& stream) {
    if (stream.type != kDecWma) return std::nullopt;
    return Msm8255WmaSuperframes::OffsetFieldBits(stream.params[kOffWmaRate], stream.params[kOffWmaChannels],
                                                  stream.params[kOffWmaBytesPerSec]);
}

bool Msm8255AacPseudoRawFraming(const Msm8255AdspStream& stream) {
    return stream.type == kDecAac && stream.params[kOffAacFormat] == kAacPseudoRaw;
}

std::optional<Msm8255AacRawStream> Msm8255AacRawFraming(const Msm8255AdspStream& stream) {
    if (stream.type != kDecAac || stream.params[kOffAacFormat] != kAacRaw) return std::nullopt;
    Msm8255AacRawStream raw;
    raw.sampling_index = AacRateIndex(stream.params[kOffRate]);
    raw.channels       = stream.params[kOffAacChannels];
    raw.low_complexity = stream.params[kOffAacObject] == kAacObjectLc;
    return raw;
}

}
