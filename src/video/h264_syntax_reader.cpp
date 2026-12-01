#include "h264_syntax_reader.h"
#include "start_code_units.h"

#include "../core/msb_bit_cursor.h"

namespace cerfcore {

namespace {

constexpr uint32_t kNalTypeMask        = 0x1Fu;
constexpr uint32_t kMaxExpGolombZeros  = 31u;
constexpr uint32_t kChromaFormat444    = 3u;
constexpr uint32_t kScalingListCount   = 8u;
constexpr uint32_t kScalingList4x4Size = 16u;
constexpr uint32_t kScalingList8x8Size = 64u;
constexpr uint32_t kLog2MaxFrameNumBase = 4u;
constexpr size_t   kSliceHeaderPrefixBytes = 64u;
constexpr uint32_t kSliceKinds         = 5u;
constexpr uint32_t kMaxSpsId           = 31u;
constexpr uint32_t kBaseBitDepth       = 8u;
constexpr uint32_t kMaxPpsId           = 255u;

constexpr uint32_t kHighProfiles[] = {kH264ProfileIdcHigh, 110u, 122u, 144u};

class SyntaxBits {
public:
    explicit SyntaxBits(const std::vector<uint8_t>& rbsp) : cursor_(rbsp.data(), rbsp.size()) {}

    bool Ok() const { return cursor_.Ok() && golomb_ok_; }

    uint32_t U(uint32_t bits) { return cursor_.Get(bits); }

    uint32_t Ue() {
        uint32_t zeros = 0;
        while (U(1u) == 0u) {
            if (!cursor_.Ok() || ++zeros > kMaxExpGolombZeros) {
                golomb_ok_ = false;
                return 0u;
            }
        }
        if (zeros == 0u) return 0u;
        return ((1u << zeros) - 1u) + U(zeros);
    }

    int32_t Se() {
        const uint32_t k = Ue();
        const auto magnitude = static_cast<int32_t>((k + 1u) / 2u);
        return (k & 1u) != 0u ? magnitude : -magnitude;
    }

private:
    MsbBitCursor cursor_;
    bool           golomb_ok_ = true;
};

bool IsHighProfile(uint32_t profile_idc) {
    for (uint32_t p : kHighProfiles) {
        if (p == profile_idc) return true;
    }
    return false;
}

void SkipScalingList(SyntaxBits& b, uint32_t size) {
    int32_t last = 8, next = 8;
    for (uint32_t j = 0; j < size && b.Ok(); ++j) {
        if (next != 0) next = (last + b.Se() + 256) % 256;
        last = next == 0 ? last : next;
    }
}

}

std::vector<H264NalUnit> H264AnnexBUnits(const uint8_t* data, size_t bytes) {
    std::vector<H264NalUnit> units;
    for (const StartCodeUnit& u : SplitStartCodeUnits(data, bytes)) {
        units.push_back({u.offset, u.bytes, data[u.offset] & kNalTypeMask});
    }
    return units;
}

std::vector<uint8_t> H264Rbsp(const uint8_t* nal, size_t bytes) {
    std::vector<uint8_t> rbsp;
    rbsp.reserve(bytes);
    uint32_t zeros = 0;
    for (size_t i = 1; i < bytes; ++i) {
        if (zeros >= 2u && nal[i] == 3u) {
            zeros = 0;
            continue;
        }
        zeros = nal[i] == 0u ? zeros + 1u : 0u;
        rbsp.push_back(nal[i]);
    }
    return rbsp;
}

std::vector<uint8_t> H264SliceHeaderRbsp(const uint8_t* nal, size_t bytes) {
    return H264Rbsp(nal, bytes < kSliceHeaderPrefixBytes ? bytes : kSliceHeaderPrefixBytes);
}

std::optional<H264Sps> ParseH264Sps(const std::vector<uint8_t>& rbsp) {
    SyntaxBits b(rbsp);
    H264Sps    sps;
    sps.profile_idc      = b.U(8u);
    sps.constraint_flags = b.U(8u);
    sps.level_idc        = b.U(8u);
    sps.sps_id           = b.Ue();
    if (sps.sps_id > kMaxSpsId) return std::nullopt;
    if (IsHighProfile(sps.profile_idc)) {
        sps.chroma_format_idc = b.Ue();
        if (sps.chroma_format_idc == kChromaFormat444) b.U(1u);
        sps.bit_depth_luma   = b.Ue() + kBaseBitDepth;
        sps.bit_depth_chroma = b.Ue() + kBaseBitDepth;
        b.U(1u);
        if (b.U(1u) != 0u) {
            for (uint32_t i = 0; i < kScalingListCount && b.Ok(); ++i) {
                if (b.U(1u) != 0u) SkipScalingList(b, i < 6u ? kScalingList4x4Size : kScalingList8x8Size);
            }
        }
    }
    sps.log2_max_frame_num = b.Ue() + kLog2MaxFrameNumBase;
    const uint32_t poc_type = b.Ue();
    if (poc_type == 0u) {
        b.Ue();
    } else if (poc_type == 1u) {
        b.U(1u);
        b.Se();
        b.Se();
        const uint32_t cycle = b.Ue();
        for (uint32_t i = 0; i < cycle && b.Ok(); ++i) b.Se();
    }
    b.Ue();
    b.U(1u);
    sps.width_mbs        = b.Ue() + 1u;
    sps.height_map_units = b.Ue() + 1u;
    sps.frame_mbs_only   = b.U(1u) != 0u;
    if (!sps.frame_mbs_only) b.U(1u);
    b.U(1u);
    if (b.U(1u) != 0u) {
        const uint32_t sub_width_c  = sps.chroma_format_idc == 1u || sps.chroma_format_idc == 2u ? 2u : 1u;
        const uint32_t sub_height_c = sps.chroma_format_idc == 1u ? 2u : 1u;
        const uint32_t unit_x = sps.chroma_format_idc == 0u ? 1u : sub_width_c;
        const uint32_t unit_y = (sps.chroma_format_idc == 0u ? 1u : sub_height_c) * (sps.frame_mbs_only ? 1u : 2u);
        sps.crop_left   = b.Ue() * unit_x;
        sps.crop_right  = b.Ue() * unit_x;
        sps.crop_top    = b.Ue() * unit_y;
        sps.crop_bottom = b.Ue() * unit_y;
    }
    if (!b.Ok()) return std::nullopt;
    return sps;
}

std::optional<uint32_t> ParseH264SpsId(const std::vector<uint8_t>& rbsp) {
    SyntaxBits b(rbsp);
    b.U(24u);
    const uint32_t sps_id = b.Ue();
    if (!b.Ok() || sps_id > kMaxSpsId) return std::nullopt;
    return sps_id;
}

std::optional<H264PpsIds> ParseH264PpsIds(const std::vector<uint8_t>& rbsp) {
    SyntaxBits b(rbsp);
    H264PpsIds ids;
    ids.pps_id = b.Ue();
    ids.sps_id = b.Ue();
    if (!b.Ok() || ids.pps_id > kMaxPpsId || ids.sps_id > kMaxSpsId) return std::nullopt;
    return ids;
}

std::optional<H264SliceStart> ParseH264SliceStart(const std::vector<uint8_t>& rbsp) {
    SyntaxBits b(rbsp);
    b.Ue();
    H264SliceStart slice;
    slice.kind   = static_cast<H264SliceKind>(b.Ue() % kSliceKinds);
    slice.pps_id = b.Ue();
    if (!b.Ok() || slice.pps_id > kMaxPpsId) return std::nullopt;
    return slice;
}

std::optional<H264SlicePicture> ParseH264SlicePicture(const std::vector<uint8_t>& rbsp, const H264Sps& sps) {
    SyntaxBits b(rbsp);
    b.Ue();
    b.Ue();
    b.Ue();
    b.U(sps.log2_max_frame_num);
    H264SlicePicture picture;
    if (!sps.frame_mbs_only) {
        picture.field_pic = b.U(1u) != 0u;
        if (picture.field_pic) picture.bottom_field = b.U(1u) != 0u;
    }
    if (!b.Ok()) return std::nullopt;
    return picture;
}

}
