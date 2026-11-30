#include "msm8255_vidc_encoder.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/state/state_stream.h>
#include "../../video/h264_encoder.h"

namespace cerfcore {

namespace {

constexpr uint32_t kStdSelEncoderH264 = 0x11u;
constexpr uint32_t kProfileMask       = 0xFFu;
constexpr uint32_t kLevelShift        = 8u;
constexpr uint32_t kLevelMask         = 0xFFu;
constexpr uint32_t kProfileRegBits    = 0xFFFFu;
constexpr uint32_t kProfileCodeBaseline = 0u;
constexpr uint32_t kProfileCodeMain     = 1u;
constexpr uint32_t kProfileCodeHigh     = 2u;
constexpr uint32_t kProfileCodeCpb      = 3u;
constexpr uint32_t kLevelCode1b         = 9u;
constexpr uint32_t kLevelCodes[]        = {9u, 10u, 11u, 12u, 13u, 20u, 21u, 22u, 30u, 31u, 32u};

constexpr uint32_t kDeblockRegisterBits = 0xFFFu;
constexpr uint32_t kBetaOffsetShift     = 2u;
constexpr uint32_t kAlphaOffsetShift    = 7u;
constexpr uint32_t kOffsetFieldMask     = 0x1Fu;
constexpr int32_t  kOffsetFieldSign     = 0x10;
constexpr int32_t  kOffsetFieldSpan     = 0x20;
constexpr int32_t  kMaxOffsetDiv2       = 6;

constexpr uint32_t kIPeriodMask            = 0xFFFFu;
constexpr uint32_t kIFrameRequest          = 0x1u;
constexpr uint32_t kFrameSkipShift         = 2u;
constexpr uint32_t kFrameSkipMask          = 0x3u;
constexpr uint32_t kFrameSkipWithVbv       = 2u;
constexpr uint32_t kVbvSizeShift           = 16u;
constexpr uint32_t kExtControlModeledLow   = kIFrameRequest | (kFrameSkipMask << kFrameSkipShift);
constexpr uint32_t kParamChangeDefinedBits = 0x7u;

constexpr uint32_t kMsliceEnable       = 0x1u;
constexpr uint32_t kMsliceSelMbCount   = 0u;
constexpr uint32_t kMsliceSelByteCount = 1u;

constexpr uint32_t kMetadataEncSlice      = 0x20u;
constexpr uint32_t kMetaInputBytes        = 32u;
constexpr uint32_t kMetaSuffixAt          = 0u;
constexpr uint32_t kMetaOutputAt          = 4u;
constexpr uint32_t kMetaDataNoneHeaderAt  = 8u;
constexpr uint32_t kMetaEncSliceHeaderAt  = 20u;
constexpr uint32_t kMetaBlockHeaderBytes  = 20u;
constexpr uint32_t kMetaDataNoneBlockSize = 24u;
constexpr uint32_t kMetaAlign             = 8u;

constexpr uint32_t kEntropyCabac        = 0x1u;
constexpr uint32_t kEntropyModelShift   = 2u;
constexpr uint32_t kEntropyModelMask    = 0x3u;
constexpr uint32_t kEntropyDefinedBits  = kEntropyCabac | (kEntropyModelMask << kEntropyModelShift);
constexpr uint32_t kMaxCabacModel       = 2u;
constexpr uint32_t kDeblockConfigMask   = 0x3u;
constexpr uint32_t kDeblockConfigLimit  = 2u;
constexpr uint32_t kRcQpMask            = 0xFFu;
constexpr uint32_t kRcDefinedBits       = kRcQpMask | (1u << 8) | (1u << 9);
constexpr uint32_t kMaxQp               = 51u;

constexpr uint32_t kMemStructLinear     = 0u;
constexpr uint32_t kMemStructTile16x16 = 2u;
constexpr uint32_t kMemStructTile64x32 = 3u;

constexpr uint32_t kFrameTypeI = 1u;
constexpr uint32_t kFrameTypeP = 2u;
constexpr uint32_t kFrameNumModulus = 16u;
constexpr uint32_t kIdrPicIdMask    = 0xFFFFu;

int32_t OffsetDiv2(uint32_t deblocking, uint32_t shift) {
    const auto field = static_cast<int32_t>((deblocking >> shift) & kOffsetFieldMask);
    return (field & kOffsetFieldSign) != 0 ? field - kOffsetFieldSpan : field;
}

bool IsLevelCode(uint32_t level) {
    for (uint32_t code : kLevelCodes) {
        if (code == level) return true;
    }
    return false;
}

bool IsBaselineProfile(uint32_t profile) { return profile == kProfileCodeBaseline || profile == kProfileCodeCpb; }

bool OffsetInRange(int32_t offset) { return offset >= -kMaxOffsetDiv2 && offset <= kMaxOffsetDiv2; }

bool ExtControlModeled(uint32_t ext) {
    const uint32_t skip = (ext >> kFrameSkipShift) & kFrameSkipMask;
    return ((ext & ((1u << kVbvSizeShift) - 1u)) & ~kExtControlModeledLow) == 0u && skip != kFrameSkipMask &&
           (skip == kFrameSkipWithVbv || (ext >> kVbvSizeShift) == 0u);
}

bool SlicesModeled(const Msm8255VidcEncodeRegs& regs, uint32_t mb_count) {
    if ((regs.mslice_enable & kMsliceEnable) == 0u) return true;
    if (regs.mslice_sel == kMsliceSelMbCount) return regs.mslice_mb >= 1u && regs.mslice_mb <= mb_count;
    return regs.mslice_sel == kMsliceSelByteCount && regs.mslice_byte != 0u;
}

}

bool Msm8255VidcEncoder::ShouldRegister() {
    return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
}

void Msm8255VidcEncoder::RequireStream(const Msm8255VidcEncodeRegs& regs, uint32_t mb_count) const {
    const uint32_t profile = regs.profile & kProfileMask;
    const uint32_t level   = (regs.profile >> kLevelShift) & kLevelMask;
    if (regs.std_sel != kStdSelEncoderH264 || profile > kProfileCodeCpb || !IsLevelCode(level) ||
        (regs.profile & ~kProfileRegBits) != 0u || regs.start_byte != 0u || regs.width == 0u || regs.height == 0u ||
        (regs.width % 2u) != 0u || (regs.height % 2u) != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vidc: encoding std_sel 0x%X profile 0x%X %ux%u start byte %u is not modeled",
                              regs.std_sel, regs.profile, regs.width, regs.height, regs.start_byte);
    }
    if (IsBaselineProfile(profile) && (regs.entropy & kEntropyCabac) != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vidc: baseline profile code %u with CABAC entropy 0x%X is not modeled", profile,
                              regs.entropy);
    }
    if (!OffsetInRange(OffsetDiv2(regs.deblocking, kAlphaOffsetShift)) ||
        !OffsetInRange(OffsetDiv2(regs.deblocking, kBetaOffsetShift))) {
        emu_.Get<Fatal>().Die("msm8255 vidc: deblocking offsets of control 0x%X are outside -6..6",
                              regs.deblocking & kDeblockRegisterBits);
    }
    if (regs.mem_struct != kMemStructLinear && regs.mem_struct != kMemStructTile16x16 &&
        regs.mem_struct != kMemStructTile64x32) {
        emu_.Get<Fatal>().Die("msm8255 vidc: reconstruction memory layout %u is not defined", regs.mem_struct);
    }
    if ((regs.entropy & ~kEntropyDefinedBits) != 0u ||
        ((regs.entropy >> kEntropyModelShift) & kEntropyModelMask) > kMaxCabacModel ||
        (regs.deblocking & kDeblockConfigMask) > kDeblockConfigLimit || (regs.rc_config & ~kRcDefinedBits) != 0u ||
        (regs.rc_config & kRcQpMask) > kMaxQp || regs.p_qp > kMaxQp) {
        emu_.Get<Fatal>().Die("msm8255 vidc: encoding entropy 0x%X deblocking 0x%X rc 0x%X p qp %u is not modeled",
                              regs.entropy, regs.deblocking, regs.rc_config, regs.p_qp);
    }
    RequireControls(regs, mb_count);
}

void Msm8255VidcEncoder::RequireControls(const Msm8255VidcEncodeRegs& regs, uint32_t mb_count) const {
    if ((regs.mslice_enable & ~kMsliceEnable) != 0u || !SlicesModeled(regs, mb_count) || regs.cir > mb_count ||
        (regs.metadata_enable & ~kMetadataEncSlice) != 0u ||
        (regs.metadata_enable != 0u && regs.metadata_input == 0u) || !ExtControlModeled(regs.ext_control) ||
        (regs.param_change & ~kParamChangeDefinedBits) != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vidc: encoding multi-slice %u sel %u mb %u byte %u cir %u metadata 0x%X at "
                              "0x%08X ext control 0x%X param change 0x%X is not modeled",
                              regs.mslice_enable, regs.mslice_sel, regs.mslice_mb, regs.mslice_byte, regs.cir,
                              regs.metadata_enable, regs.metadata_input, regs.ext_control, regs.param_change);
    }
}

namespace {

H264StreamConfig StreamConfig(const Msm8255VidcEncodeRegs& regs) {
    const uint32_t   profile = regs.profile & kProfileMask;
    const uint32_t   level   = (regs.profile >> kLevelShift) & kLevelMask;
    H264StreamConfig config;
    config.width             = regs.width;
    config.height            = regs.height;
    config.profile_idc       = profile == kProfileCodeMain ? kH264ProfileIdcMain
                               : profile == kProfileCodeHigh ? kH264ProfileIdcHigh
                                                             : kH264ProfileIdcBaseline;
    config.constraint_set1   = profile == kProfileCodeCpb;
    config.level_1b          = level == kLevelCode1b;
    config.level_idc         = level;
    config.cabac             = (regs.entropy & kEntropyCabac) != 0u;
    config.cabac_init_idc    = (regs.entropy >> kEntropyModelShift) & kEntropyModelMask;
    config.deblocking_idc    = regs.deblocking & kDeblockConfigMask;
    config.alpha_offset_div2 = OffsetDiv2(regs.deblocking, kAlphaOffsetShift);
    config.beta_offset_div2  = OffsetDiv2(regs.deblocking, kBetaOffsetShift);
    config.i_qp              = regs.rc_config & kRcQpMask;
    config.p_qp              = regs.p_qp;
    if ((regs.mslice_enable & kMsliceEnable) != 0u) {
        const bool by_mb  = regs.mslice_sel == kMsliceSelMbCount;
        config.slice_mode = by_mb ? H264SliceMode::MbCount : H264SliceMode::ByteCount;
        config.slice_size = by_mb ? regs.mslice_mb : regs.mslice_byte;
    }
    return config;
}

H264Picture EmptyPicture(const H264Encoder& encoder) {
    H264Picture pic;
    pic.width  = encoder.WidthMbs() * 16u;
    pic.height = encoder.HeightMbs() * 16u;
    pic.y.assign(static_cast<size_t>(pic.width) * pic.height, 0u);
    pic.cb.assign(pic.y.size() / 4u, 0u);
    pic.cr.assign(pic.y.size() / 4u, 0u);
    return pic;
}

size_t PictureBytes(const H264Picture& pic) { return pic.y.size() + pic.cb.size() + pic.cr.size(); }

}

void Msm8255VidcEncoder::ReadNv12Input(const Msm8255VidcEncodeRegs& regs, H264Picture& pic) const {
    auto& mem = emu_.Get<EmulatedMemory>();
    mem.CopyOut(regs.cur_y, pic.y.data(), pic.y.size());
    std::vector<uint8_t> chroma(pic.y.size() / 2u);
    mem.CopyOut(regs.cur_c, chroma.data(), chroma.size());
    for (size_t i = 0; i < pic.cb.size(); ++i) {
        pic.cb[i] = chroma[2u * i];
        pic.cr[i] = chroma[2u * i + 1u];
    }
}

bool Msm8255VidcEncoder::WriteOutput(const Msm8255VidcEncodeRegs& regs, const std::vector<uint8_t>& bytes) {
    if (regs.ext_end <= regs.ext_start || bytes.size() > regs.ext_end - regs.ext_start) return false;
    emu_.Get<EmulatedMemory>().CopyIn(regs.ext_start, bytes.data(), bytes.size());
    return true;
}

void Msm8255VidcEncoder::WriteSliceMetadata(const Msm8255VidcEncodeRegs& regs,
                                            const std::vector<uint32_t>& slice_bytes) {
    auto&   mem = emu_.Get<EmulatedMemory>();
    uint8_t input[kMetaInputBytes];
    mem.CopyOut(regs.metadata_input, input, sizeof(input));
    const uint32_t       suffix     = cerf::le::U32(input, kMetaSuffixAt);
    const uint32_t       output_at  = cerf::le::U32(input, kMetaOutputAt);
    const auto           count      = static_cast<uint32_t>(slice_bytes.size());
    const uint32_t       data_bytes = 4u + 8u * count;
    const uint32_t       block_size = (kMetaBlockHeaderBytes + data_bytes + kMetaAlign - 1u) & ~(kMetaAlign - 1u);
    std::vector<uint8_t> out;
    cerf::le::Append32(out, block_size);
    for (uint32_t at = kMetaEncSliceHeaderAt; at < kMetaEncSliceHeaderAt + 12u; at += 4u) {
        cerf::le::Append32(out, cerf::le::U32(input, at));
    }
    cerf::le::Append32(out, data_bytes);
    cerf::le::Append32(out, count);
    uint32_t offset = 0u;
    for (uint32_t size : slice_bytes) {
        cerf::le::Append32(out, offset);
        cerf::le::Append32(out, size);
        offset += size;
    }
    out.resize(block_size, 0u);
    cerf::le::Append32(out, kMetaDataNoneBlockSize);
    for (uint32_t at = kMetaDataNoneHeaderAt; at < kMetaDataNoneHeaderAt + 12u; at += 4u) {
        cerf::le::Append32(out, cerf::le::U32(input, at));
    }
    cerf::le::Append32(out, 0u);
    cerf::le::Append32(out, 0u);
    if (out.size() > suffix) {
        emu_.Get<Fatal>().Die("msm8255 vidc: slice metadata of %u bytes does not fit the %u-byte metadata area",
                              static_cast<uint32_t>(out.size()), suffix);
    }
    mem.CopyIn(output_at, out.data(), out.size());
}

Msm8255VidcEncodeResult Msm8255VidcEncoder::InitCodec(uint32_t channel, const Msm8255VidcEncodeRegs& regs) {
    const H264Encoder encoder(StreamConfig(regs));
    RequireStream(regs, encoder.MbCount());
    if (sessions_[channel].open) {
        emu_.Get<Fatal>().Die("msm8255 vidc: codec init on channel %u whose codec is already initialized", channel);
    }
    const std::vector<uint8_t> header = encoder.SequenceHeader();
    sessions_[channel] = Session{0u, 0u, 0u, true};
    Msm8255VidcEncodeResult result;
    result.needed      = static_cast<uint32_t>(header.size());
    result.buffer_full = !WriteOutput(regs, header);
    result.bytes       = result.buffer_full ? 0u : result.needed;
    return result;
}

Msm8255VidcEncodeResult Msm8255VidcEncoder::EncodeFrame(uint32_t channel, const Msm8255VidcEncodeRegs& regs) {
    Session& s = sessions_[channel];
    if (!s.open) emu_.Get<Fatal>().Die("msm8255 vidc: frame run on channel %u before its codec init", channel);
    const H264Encoder encoder(StreamConfig(regs));
    RequireStream(regs, encoder.MbCount());
    auto&             mem   = emu_.Get<EmulatedMemory>();
    H264Picture       input = EmptyPicture(encoder);
    H264Picture       recon = EmptyPicture(encoder);
    if (PictureBytes(recon) > regs.dpb_size) {
        emu_.Get<Fatal>().Die("msm8255 vidc: reference picture of %u bytes does not fit the %u-byte encoder DPB",
                              static_cast<uint32_t>(PictureBytes(recon)), regs.dpb_size);
    }
    ReadNv12Input(regs, input);
    const bool idr = s.frames_since_idr == 0u || (regs.ext_control & kIFrameRequest) != 0u ||
                     s.frames_since_idr > (regs.i_period & kIPeriodMask);
    if (!idr) {
        mem.CopyOut(regs.dpb_addr, recon.y.data(), recon.y.size());
        mem.CopyOut(regs.dpb_addr + static_cast<uint32_t>(recon.y.size()), recon.cb.data(), recon.cb.size());
        mem.CopyOut(regs.dpb_addr + static_cast<uint32_t>(recon.y.size() + recon.cb.size()), recon.cr.data(),
                    recon.cr.size());
    }
    H264FrameParams params;
    params.idr                     = idr;
    params.frame_num               = idr ? 0u : s.frames_since_idr % kFrameNumModulus;
    params.idr_pic_id              = s.idr_pic_id;
    params.refresh_first           = s.refresh_next;
    params.refresh_count           = regs.cir;
    const H264EncodedFrame encoded = encoder.EncodeFrame(input, recon, params);
    Msm8255VidcEncodeResult result;
    result.needed      = static_cast<uint32_t>(encoded.bytes.size());
    result.buffer_full = !WriteOutput(regs, encoded.bytes);
    if (result.buffer_full) return result;
    mem.CopyIn(regs.dpb_addr, recon.y.data(), recon.y.size());
    mem.CopyIn(regs.dpb_addr + static_cast<uint32_t>(recon.y.size()), recon.cb.data(), recon.cb.size());
    mem.CopyIn(regs.dpb_addr + static_cast<uint32_t>(recon.y.size() + recon.cb.size()), recon.cr.data(),
               recon.cr.size());
    if (regs.metadata_enable != 0u) {
        WriteSliceMetadata(regs, encoded.slice_bytes);
        result.metadata_written = true;
    }
    if (idr) s.idr_pic_id = (s.idr_pic_id + 1u) & kIdrPicIdMask;
    s.frames_since_idr = idr ? 1u : s.frames_since_idr + 1u;
    s.refresh_next     = encoded.refresh_next;
    result.bytes       = result.needed;
    result.frame_type  = idr ? kFrameTypeI : kFrameTypeP;
    return result;
}

void Msm8255VidcEncoder::EndChannel(uint32_t channel) { sessions_[channel] = Session{}; }

void Msm8255VidcEncoder::Reset() { sessions_.fill(Session{}); }

void Msm8255VidcEncoder::SaveState(StateWriter& w) const {
    for (const Session& s : sessions_) {
        w.Write("vidc_enc_frames_since_idr", s.frames_since_idr);
        w.Write("vidc_enc_idr_pic_id", s.idr_pic_id);
        w.Write("vidc_enc_refresh_next", s.refresh_next);
        w.Write<uint8_t>("vidc_enc_open", s.open ? 1u : 0u);
    }
}

void Msm8255VidcEncoder::RestoreState(StateReader& r) {
    for (Session& s : sessions_) {
        uint8_t open = 0u;
        r.Read("vidc_enc_frames_since_idr", s.frames_since_idr);
        r.Read("vidc_enc_idr_pic_id", s.idr_pic_id);
        r.Read("vidc_enc_refresh_next", s.refresh_next);
        r.Read("vidc_enc_open", open);
        s.open = open != 0u;
    }
}

REGISTER_SERVICE(Msm8255VidcEncoder);

}
