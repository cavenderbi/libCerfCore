#include "msm8255_vidc_stream_syntax.h"
#include "msm8255_reg_fields.h"
#include "msm8255_vidc_regs.h"

#include "../../video/h263_syntax_reader.h"
#include "../../video/h264_syntax_reader.h"
#include "../../video/mpeg4_syntax_reader.h"
#include "../../video/vc1_syntax_reader.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace cerfcore {

namespace {

constexpr uint32_t kCodecMpeg4 = 0u;
constexpr uint32_t kCodecH264  = 1u;
constexpr uint32_t kCodecDivx  = 2u;
constexpr uint32_t kCodecXvid  = 3u;
constexpr uint32_t kCodecH263  = 4u;
constexpr uint32_t kCodecVc1   = 6u;

using namespace msm8255_vidc;

constexpr uint32_t kMbPixels       = 16u;
constexpr uint32_t kH264BitDepth   = 8u;
constexpr uint32_t kMbBytes        = 384u;
constexpr uint32_t kDpbKilobyte    = 1024u;
constexpr uint32_t kMaxDpbFrames   = 16u;
constexpr uint32_t kHostDpbMargin  = 2u;

constexpr uint32_t kMpeg4MinDpb              = 3u;
constexpr uint32_t kH263MinDpb               = 2u;
constexpr uint32_t kMpeg4ProfileSimple       = 0x0u;
constexpr uint32_t kMpeg4SimpleLevel0        = 8u;
constexpr uint32_t kMpeg4SimpleType          = 1u;
constexpr uint32_t kMpeg4AdvancedSimpleType  = 17u;
constexpr uint32_t kMpeg4ProfileAdvancedSimple = 0xFu;
constexpr uint32_t kMpeg4AdvancedSimpleMaxLevel = 5u;
constexpr uint32_t kMpeg4AdvancedSimpleLevel3b  = 7u;
constexpr uint32_t kProfileLevelShift        = 4u;
constexpr uint32_t kNibble                   = 0xFu;
constexpr uint32_t kVc1MinDpb                = 4u;

struct LevelDpb {
    uint32_t level_idc;
    uint32_t max_dpb_half_kib;
};

constexpr LevelDpb kLevelDpb[] = {
    {9u, 297u},     {10u, 297u},    {11u, 675u},    {12u, 1782u},   {13u, 1782u},   {20u, 1782u},
    {21u, 3564u},   {22u, 6075u},   {30u, 6075u},   {31u, 13500u},  {32u, 15360u},  {40u, 24576u},
    {41u, 24576u},  {42u, 26112u},  {50u, 82800u},  {51u, 138240u},
};

struct ProfileCode {
    uint32_t profile_idc;
    uint32_t code;
};

constexpr ProfileCode kProfileCodes[] = {
    {kH264ProfileIdcBaseline, kProfileH264Baseline},
    {kH264ProfileIdcMain, kProfileH264Main},
    {kH264ProfileIdcHigh, kProfileH264High}};

bool IsMpeg4Family(uint32_t codec) { return codec == kCodecMpeg4 || codec == kCodecDivx || codec == kCodecXvid; }

std::vector<uint8_t> Prefix(const std::vector<uint8_t>& unit, size_t bytes) {
    return std::vector<uint8_t>(unit.begin(), unit.begin() + static_cast<std::ptrdiff_t>(bytes));
}

uint32_t H264LevelCode(const H264Sps& sps) {
    return sps.level_idc == kH264LevelIdc11 && (sps.constraint_flags & kH264ConstraintSet3) != 0u &&
                   sps.profile_idc != kH264ProfileIdcHigh
               ? kH264LevelIdc1b
               : sps.level_idc;
}

std::optional<uint32_t> H264MinDpb(const H264Sps& sps) {
    const uint32_t  level = H264LevelCode(sps);
    const LevelDpb* dpb   = std::find_if(std::begin(kLevelDpb), std::end(kLevelDpb),
                                         [&](const LevelDpb& l) { return l.level_idc == level; });
    if (dpb == std::end(kLevelDpb)) return std::nullopt;
    const uint32_t frame_bytes = sps.width_mbs * sps.FrameHeightInMbs() * kMbBytes;
    return std::min(dpb->max_dpb_half_kib * kDpbKilobyte / 2u / frame_bytes, kMaxDpbFrames) + kHostDpbMargin;
}

bool WithinCore(uint32_t width, uint32_t height) {
    const uint32_t macroblocks = ((width + kMbPixels - 1u) / kMbPixels) * ((height + kMbPixels - 1u) / kMbPixels);
    return width <= kMaxFrameDimension && height <= kMaxFrameDimension && macroblocks <= kMaxMacroblocks;
}

std::optional<Msm8255VidcStreamHeader> Fail(Msm8255VidcHeaderFailure& failure, uint32_t code, std::string reason) {
    failure.code   = code;
    failure.reason = std::move(reason);
    return std::nullopt;
}

std::optional<Msm8255VidcStreamHeader> ParseH264(const std::vector<uint8_t>& unit, const Msm8255VidcStreamHeader* prior,
                                                 Msm8255VidcHeaderFailure& failure) {
    size_t header_bytes = unit.size();
    for (const H264NalUnit& nal : H264AnnexBUnits(unit.data(), unit.size())) {
        if (IsH264Vcl(nal.type)) {
            header_bytes = nal.offset - 3u;
            while (header_bytes > 0u && unit[header_bytes - 1u] == 0u) --header_bytes;
            break;
        }
    }
    H264ParameterSets sets = prior != nullptr && prior->codec == kCodecH264 ? prior->parameter_sets : H264ParameterSets{};
    sets.Absorb(unit.data(), header_bytes);
    const auto sps = sets.Active(unit.data() + header_bytes, unit.size() - header_bytes);
    if (!sps) return Fail(failure, kErrHeaderNotFound, "has no active H.264 SPS");
    const ProfileCode* profile = std::find_if(std::begin(kProfileCodes), std::end(kProfileCodes),
                                              [&](const ProfileCode& p) { return p.profile_idc == sps->profile_idc; });
    const auto min_dpb = H264MinDpb(*sps);
    if (profile == std::end(kProfileCodes) || !min_dpb || sps->chroma_format_idc != 1u ||
        sps->bit_depth_luma != kH264BitDepth || sps->bit_depth_chroma != kH264BitDepth) {
        return Fail(failure, kErrUnsupportedFeatureInProfile,
                    "has H.264 profile " + std::to_string(sps->profile_idc) + " level " +
                        std::to_string(H264LevelCode(*sps)) + " chroma format " +
                        std::to_string(sps->chroma_format_idc) + " bit depth " + std::to_string(sps->bit_depth_luma));
    }
    Msm8255VidcStreamHeader h;
    h.codec           = kCodecH264;
    h.host_codec      = HostVideoCodec::kH264;
    h.width           = sps->width_mbs * kMbPixels;
    h.height          = sps->FrameHeightInMbs() * kMbPixels;
    h.min_dpb         = *min_dpb;
    h.interlaced      = !sps->frame_mbs_only;
    h.profile_level   = profile->code | (H264LevelCode(*sps) << kLevelShift);
    h.crop_horizontal = msm8255_reg_fields::Join(sps->crop_left, sps->crop_right);
    h.crop_vertical   = msm8255_reg_fields::Join(sps->crop_top, sps->crop_bottom);
    h.consumed        = static_cast<uint32_t>(header_bytes);
    h.extradata       = Prefix(unit, header_bytes);
    h.parameter_sets  = std::move(sets);
    return h;
}

std::optional<uint32_t> Mpeg4ProfileLevel(const Mpeg4Config& config) {
    if (!config.profile_and_level) {
        if (config.vol.object_type == kMpeg4AdvancedSimpleType) return kProfileMpeg4AdvancedSimple;
        if (config.vol.object_type == kMpeg4SimpleType) return kProfileMpeg4Simple;
        return std::nullopt;
    }
    const uint32_t profile = (*config.profile_and_level >> kProfileLevelShift) & kNibble;
    const uint32_t level   = *config.profile_and_level & kNibble;
    if (profile == kMpeg4ProfileSimple) {
        return kProfileMpeg4Simple | ((level == kMpeg4SimpleLevel0 ? 0u : level) << kLevelShift);
    }
    if (profile == kMpeg4ProfileAdvancedSimple && level <= kMpeg4AdvancedSimpleMaxLevel) {
        return kProfileMpeg4AdvancedSimple | (level << kLevelShift);
    }
    if (profile == kMpeg4ProfileAdvancedSimple && level == kMpeg4AdvancedSimpleLevel3b) {
        return kProfileMpeg4AdvancedSimple | (kLevelMpeg4Level3b << kLevelShift);
    }
    return std::nullopt;
}

std::optional<Msm8255VidcStreamHeader> ParseMpeg4(uint32_t codec, const std::vector<uint8_t>& unit,
                                                  Msm8255VidcHeaderFailure& failure) {
    const auto config = ParseMpeg4Config(unit.data(), unit.size());
    if (!config) return Fail(failure, kErrHeaderNotFound, "has no MPEG-4 VOL");
    const auto profile_level = Mpeg4ProfileLevel(*config);
    if (!config->vol.rectangular || !profile_level) {
        return Fail(failure, kErrUnsupportedFeatureInProfile,
                    "has an MPEG-4 VOL of object type " + std::to_string(config->vol.object_type) +
                        (config->vol.rectangular ? "" : " with a non-rectangular shape"));
    }
    Msm8255VidcStreamHeader h;
    h.codec               = codec;
    h.host_codec          = HostVideoCodec::kMpeg4;
    h.width               = config->vol.width;
    h.height              = config->vol.height;
    h.min_dpb             = kMpeg4MinDpb;
    h.profile_level       = *profile_level;
    h.interlaced          = config->vol.interlaced;
    h.data_partitioned    = config->vol.data_partitioned;
    h.consumed            = static_cast<uint32_t>(config->header_bytes);
    h.time_increment_bits = config->vol.time_increment_bits;
    h.extradata           = Prefix(unit, config->header_bytes);
    return h;
}

std::optional<Msm8255VidcStreamHeader> ParseH263(const std::vector<uint8_t>& unit, Msm8255VidcHeaderFailure& failure) {
    const auto picture = ParseH263Picture(unit.data(), unit.size());
    if (!picture || picture->type != H263PictureType::kIntra || !picture->width || !picture->height) {
        return Fail(failure, kErrHeaderNotFound, "has no H.263 intra picture header");
    }
    Msm8255VidcStreamHeader h;
    h.codec      = kCodecH263;
    h.host_codec = HostVideoCodec::kH263;
    h.width      = *picture->width;
    h.height     = *picture->height;
    h.min_dpb    = kH263MinDpb;
    return h;
}

std::optional<Vc1SequenceHeader> Vc1Header(const std::vector<uint8_t>& unit) {
    const auto advanced = ParseVc1AdvancedHeader(unit.data(), unit.size());
    if (advanced) return advanced;
    return ParseVc1StructC(unit.data(), unit.size());
}

std::vector<uint8_t> Vc1PriorSequence(const Msm8255VidcStreamHeader& prior) {
    const auto old = ParseVc1AdvancedHeader(prior.extradata.data(), prior.extradata.size());
    if (!old) return {};
    const auto first = prior.extradata.begin() + static_cast<std::ptrdiff_t>(old->sequence_offset);
    return std::vector<uint8_t>(first, first + static_cast<std::ptrdiff_t>(old->sequence_bytes));
}

std::optional<Msm8255VidcStreamHeader> ParseVc1(const std::vector<uint8_t>& unit, uint32_t frame_width,
                                                uint32_t frame_height, const Msm8255VidcStreamHeader* prior,
                                                Msm8255VidcHeaderFailure& failure) {
    std::vector<uint8_t> header_unit = unit;
    if (prior != nullptr && prior->codec == kCodecVc1 && prior->host_codec == HostVideoCodec::kVc1 &&
        !ParseVc1AdvancedHeader(unit.data(), unit.size())) {
        header_unit = Vc1PriorSequence(*prior);
        header_unit.insert(header_unit.end(), unit.begin(), unit.end());
    }
    const size_t carried = header_unit.size() - unit.size();
    const auto   seq     = Vc1Header(header_unit);
    if (!seq || seq->header_bytes < carried) return Fail(failure, kErrHeaderNotFound, "has no VC-1 sequence header");
    if (seq->profile == kVc1ProfileComplex) {
        return Fail(failure, kErrUnsupportedFeatureInProfile, "has a VC-1 Complex profile stream");
    }
    const bool              advanced = seq->profile == kVc1ProfileAdvanced;
    Msm8255VidcStreamHeader h;
    h.codec         = kCodecVc1;
    h.host_codec    = advanced ? HostVideoCodec::kVc1 : HostVideoCodec::kWmv3;
    h.width         = advanced ? seq->coded_width : frame_width;
    h.height        = advanced ? seq->coded_height : frame_height;
    h.min_dpb       = kVc1MinDpb;
    h.profile_level = advanced ? kProfileVc1Advanced | (seq->level << kLevelShift) : seq->profile;
    h.interlaced    = seq->interlace;
    h.consumed      = static_cast<uint32_t>(seq->header_bytes - carried);
    h.extradata     = Prefix(header_unit, seq->header_bytes);
    h.vc1           = seq;
    if (h.width == 0u || h.height == 0u) return Fail(failure, kErrHeaderNotFound, "has a VC-1 stream with no frame size");
    return h;
}

uint32_t Vc1FrameType(const Msm8255VidcStreamHeader& header, const std::vector<uint8_t>& unit) {
    const auto type = ParseVc1Picture(unit.data(), unit.size(), *header.vc1);
    if (!type || *type == Vc1PictureType::kSkipped) return kFrameNotCoded;
    if (*type == Vc1PictureType::kI) return kFrameI;
    if (*type == Vc1PictureType::kB || *type == Vc1PictureType::kBi) return kFrameB;
    return kFrameP;
}

uint32_t H264SliceType(H264SliceKind kind) {
    if (kind == H264SliceKind::kB) return kFrameB;
    if (kind == H264SliceKind::kP || kind == H264SliceKind::kSp) return kFrameP;
    return kFrameI;
}

Msm8255VidcUnitInfo H264UnitInfo(const Msm8255VidcStreamHeader& header, const std::vector<uint8_t>& unit) {
    Msm8255VidcUnitInfo info;
    const auto          sps = header.parameter_sets.Active(unit.data(), unit.size());
    bool first = true, frame = false, top = false, bottom = false;
    for (const H264NalUnit& nal : H264AnnexBUnits(unit.data(), unit.size())) {
        if (!IsH264Vcl(nal.type)) continue;
        const std::vector<uint8_t> rbsp = H264SliceHeaderRbsp(unit.data() + nal.offset, nal.bytes);
        if (first) {
            const auto slice = ParseH264SliceStart(rbsp);
            if (!slice || !sps) return info;
            info.frame_type = H264SliceType(slice->kind) | (nal.type == kH264NalIdr ? kFrameIdrBit : 0u);
            first           = false;
        }
        const auto picture = ParseH264SlicePicture(rbsp, *sps);
        if (!picture) return Msm8255VidcUnitInfo{};
        frame  |= !picture->field_pic;
        top    |= picture->field_pic && !picture->bottom_field;
        bottom |= picture->field_pic && picture->bottom_field;
    }
    if (first || frame || top == bottom) return info;
    info.fields = top ? Msm8255VidcFieldCoding::kTopField : Msm8255VidcFieldCoding::kBottomField;
    info.frame_type |= kFrameFieldInputBit;
    return info;
}

uint32_t Mpeg4FrameType(const Msm8255VidcStreamHeader& header, const std::vector<uint8_t>& unit) {
    Mpeg4Vol vol;
    vol.time_increment_bits = header.time_increment_bits;
    const auto kind         = ParseMpeg4Vop(unit.data(), unit.size(), vol);
    if (!kind || *kind == Mpeg4VopKind::kNotCoded) return kFrameNotCoded;
    if (*kind == Mpeg4VopKind::kI) return kFrameI;
    if (*kind == Mpeg4VopKind::kB) return kFrameB;
    return kFrameP;
}

uint32_t H263FrameType(const std::vector<uint8_t>& unit) {
    const auto picture = ParseH263Picture(unit.data(), unit.size());
    if (!picture) return kFrameNotCoded;
    switch (picture->type) {
        case H263PictureType::kIntra:
        case H263PictureType::kEi:
            return kFrameI;
        case H263PictureType::kB:
            return kFrameB;
        default:
            return kFrameP;
    }
}

}

std::optional<Msm8255VidcStreamHeader> Msm8255VidcParseStreamHeader(uint32_t codec, const std::vector<uint8_t>& unit,
                                                                     uint32_t frame_width, uint32_t frame_height,
                                                                     const Msm8255VidcStreamHeader* prior,
                                                                     Msm8255VidcHeaderFailure& failure) {
    std::optional<Msm8255VidcStreamHeader> header;
    if (codec == kCodecH264) {
        header = ParseH264(unit, prior, failure);
    } else if (IsMpeg4Family(codec)) {
        header = ParseMpeg4(codec, unit, failure);
    } else if (codec == kCodecH263) {
        header = ParseH263(unit, failure);
    } else if (codec == kCodecVc1) {
        header = ParseVc1(unit, frame_width, frame_height, prior, failure);
    } else {
        return Fail(failure, 0u, "uses codec " + std::to_string(codec) + ", which is not modeled");
    }
    if (header && !WithinCore(header->width, header->height)) {
        return Fail(failure, kErrResolutionNotSupported,
                    "has a " + std::to_string(header->width) + "x" + std::to_string(header->height) + " picture");
    }
    return header;
}

bool Msm8255VidcFieldRows(uint32_t codec, bool interlaced) { return interlaced && !IsMpeg4Family(codec); }

std::optional<Vc1SequenceHeader> Msm8255VidcVc1Sequence(const Msm8255VidcStreamHeader& header) {
    if (header.codec != kCodecVc1) return std::nullopt;
    return Vc1Header(header.extradata);
}

Msm8255VidcUnitInfo Msm8255VidcAnalyzeUnit(const Msm8255VidcStreamHeader& header, const std::vector<uint8_t>& unit) {
    if (header.codec == kCodecH264) return H264UnitInfo(header, unit);
    Msm8255VidcUnitInfo info;
    if (header.codec == kCodecH263) {
        info.frame_type = H263FrameType(unit);
    } else if (header.codec == kCodecVc1) {
        info.frame_type = Vc1FrameType(header, unit);
    } else {
        info.frame_type = Mpeg4FrameType(header, unit);
    }
    return info;
}

std::optional<Msm8255VidcInBandFormat> Msm8255VidcInBandFormatOf(const Msm8255VidcStreamHeader& header,
                                                                  const std::vector<uint8_t>& unit) {
    if (header.codec == kCodecH264) {
        const auto sps = header.parameter_sets.Active(unit.data(), unit.size());
        if (!sps) return std::nullopt;
        return Msm8255VidcInBandFormat{sps->width_mbs * kMbPixels, sps->FrameHeightInMbs() * kMbPixels,
                                       !sps->frame_mbs_only, H264MinDpb(*sps)};
    }
    if (header.codec == kCodecH263) {
        const auto picture = ParseH263Picture(unit.data(), unit.size());
        if (!picture || !picture->width || !picture->height) return std::nullopt;
        return Msm8255VidcInBandFormat{*picture->width, *picture->height, false, header.min_dpb};
    }
    if (header.codec == kCodecVc1) {
        if (header.host_codec != HostVideoCodec::kVc1) return std::nullopt;
        if (const auto seq = ParseVc1AdvancedHeader(unit.data(), unit.size())) {
            return Msm8255VidcInBandFormat{seq->coded_width, seq->coded_height, seq->interlace, header.min_dpb};
        }
        const auto size = ParseVc1EntryPointSize(unit.data(), unit.size(), *header.vc1);
        if (!size) return std::nullopt;
        return Msm8255VidcInBandFormat{size->width, size->height, header.vc1->interlace, header.min_dpb};
    }
    const auto config = ParseMpeg4Config(unit.data(), unit.size());
    if (!config || !config->vol.rectangular) return std::nullopt;
    return Msm8255VidcInBandFormat{config->vol.width, config->vol.height, config->vol.interlaced, header.min_dpb};
}

void Msm8255VidcAbsorbUnit(Msm8255VidcStreamHeader& header, const std::vector<uint8_t>& unit) {
    if (header.codec == kCodecH264) header.parameter_sets.Absorb(unit.data(), unit.size());
}

std::vector<uint8_t> Msm8255VidcDecoderExtradata(const Msm8255VidcStreamHeader& header) {
    if (header.codec == kCodecH264) return header.parameter_sets.AnnexB();
    return header.extradata;
}

bool Msm8255VidcIsAccessPoint(const Msm8255VidcStreamHeader& header, uint32_t frame_type) {
    if (header.codec == kCodecH264) return (frame_type & kFrameIdrBit) != 0u;
    return (frame_type & kFrameTypeMask) == kFrameI;
}

uint32_t Msm8255VidcPictureFrameType(HostVideoPictureKind kind) {
    if (kind == HostVideoPictureKind::kBidirectional) return kFrameB;
    if (kind == HostVideoPictureKind::kPredicted) return kFrameP;
    return kFrameI;
}

}
