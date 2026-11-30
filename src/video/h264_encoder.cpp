#include "h264_encoder.h"

#include "h264_deblocking_filter.h"
#include "h264_slice_data_writer.h"
#include "../core/msb_bit_writer.h"

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint32_t kMbSize       = 16u;
constexpr uint32_t kChromaMbSize = 8u;
constexpr uint32_t kChromaBlock  = 4u;
constexpr uint32_t kMidSample    = 128u;
constexpr uint8_t  kMinPcmSample = 1u;

constexpr uint32_t kNalRefIdcReference = 3u;
constexpr uint32_t kNalSliceNonIdr     = 1u;
constexpr uint32_t kNalSliceIdr        = 5u;
constexpr uint32_t kNalSps             = 7u;
constexpr uint32_t kNalPps             = 8u;

constexpr uint32_t kSliceTypeP = 0u;
constexpr uint32_t kSliceTypeI = 2u;

constexpr uint32_t kLog2MaxFrameNumMinus4    = 0u;
constexpr uint32_t kPocTypeFromFrameNum      = 2u;
constexpr uint32_t kNumRefFrames             = 1u;
constexpr uint32_t kDeblockingDisabled       = 1u;
constexpr uint32_t kDeblockingSkipSliceEdges = 2u;
constexpr uint32_t kCropUnit                 = 2u;
constexpr int32_t  kPicInitQp                = 26;
constexpr uint32_t kConstraintSet1Bit        = 0x40u;
constexpr uint32_t kConstraintSet3Bit        = 0x10u;
constexpr uint32_t kChromaFormat420          = 1u;
constexpr uint32_t kLevelIdc1bHigh           = 9u;
constexpr uint32_t kLevelIdc1bConstrained    = 11u;

constexpr uint8_t kStartCode[] = {0x00u, 0x00u, 0x00u, 0x01u};
constexpr uint8_t kEmulationPrevention = 0x03u;

}

H264Encoder::H264Encoder(const H264StreamConfig& config)
    : config_(config),
      width_mbs_((config.width + kMbSize - 1u) / kMbSize),
      height_mbs_((config.height + kMbSize - 1u) / kMbSize) {}

std::vector<uint8_t> H264Encoder::SequenceHeader() const {
    const bool     high      = config_.profile_idc == kH264ProfileIdcHigh;
    const bool     set3      = config_.level_1b && !high;
    const uint32_t level_idc = !config_.level_1b ? config_.level_idc : high ? kLevelIdc1bHigh : kLevelIdc1bConstrained;
    MsbBitWriter   sps;
    sps.Put(config_.profile_idc, 8u);
    sps.Put((config_.constraint_set1 ? kConstraintSet1Bit : 0u) | (set3 ? kConstraintSet3Bit : 0u), 8u);
    sps.Put(level_idc, 8u);
    sps.PutUe(0u);
    if (high) {
        sps.PutUe(kChromaFormat420);
        sps.PutUe(0u);
        sps.PutUe(0u);
        sps.Put(0u, 1u);
        sps.Put(0u, 1u);
    }
    sps.PutUe(kLog2MaxFrameNumMinus4);
    sps.PutUe(kPocTypeFromFrameNum);
    sps.PutUe(kNumRefFrames);
    sps.Put(0u, 1u);
    sps.PutUe(width_mbs_ - 1u);
    sps.PutUe(height_mbs_ - 1u);
    sps.Put(1u, 1u);
    sps.Put(1u, 1u);
    const uint32_t crop_right  = (width_mbs_ * kMbSize - config_.width) / kCropUnit;
    const uint32_t crop_bottom = (height_mbs_ * kMbSize - config_.height) / kCropUnit;
    const bool     crop        = crop_right != 0u || crop_bottom != 0u;
    sps.Put(crop ? 1u : 0u, 1u);
    if (crop) {
        sps.PutUe(0u);
        sps.PutUe(crop_right);
        sps.PutUe(0u);
        sps.PutUe(crop_bottom);
    }
    sps.Put(0u, 1u);
    sps.PutTrailingBits();

    MsbBitWriter pps;
    pps.PutUe(0u);
    pps.PutUe(0u);
    pps.Put(config_.cabac ? 1u : 0u, 1u);
    pps.Put(0u, 1u);
    pps.PutUe(0u);
    pps.PutUe(0u);
    pps.PutUe(0u);
    pps.Put(0u, 1u);
    pps.Put(0u, 2u);
    pps.PutSe(0);
    pps.PutSe(0);
    pps.PutSe(0);
    pps.Put(1u, 1u);
    pps.Put(0u, 1u);
    pps.Put(0u, 1u);
    pps.PutTrailingBits();

    std::vector<uint8_t> out;
    AppendNal(out, kNalRefIdcReference, kNalSps, sps.Bytes());
    AppendNal(out, kNalRefIdcReference, kNalPps, pps.Bytes());
    return out;
}

H264EncodedFrame H264Encoder::EncodeFrame(const H264Picture& input, H264Picture& reconstruction,
                                          const H264FrameParams& frame) const {
    const uint32_t          total     = MbCount();
    const H264Picture       reference = reconstruction;
    std::vector<H264MbKind> kinds(total, H264MbKind::Skip);
    std::vector<uint32_t>   slice_first(total, 0u);
    SliceContext            ctx;
    ctx.input     = &input;
    ctx.reference = &reference;
    ctx.recon     = &reconstruction;
    ctx.kinds     = &kinds;
    ctx.frame     = &frame;
    ctx.qp        = frame.idr ? config_.i_qp : config_.p_qp;
    H264EncodedFrame out;
    for (uint32_t first = 0; first < total;) {
        uint32_t end = total;
        if (config_.slice_mode == H264SliceMode::ByteCount) {
            end = ByteCountSliceEnd(ctx, first);
        } else {
            if (config_.slice_mode == H264SliceMode::MbCount) end = std::min(total, first + config_.slice_size);
            Decide(ctx, first, end);
        }
        std::fill(slice_first.begin() + first, slice_first.begin() + end, first);
        const std::vector<uint8_t> nal = SliceNal(ctx, first, end);
        out.slice_bytes.push_back(static_cast<uint32_t>(nal.size()));
        out.bytes.insert(out.bytes.end(), nal.begin(), nal.end());
        first = end;
    }
    if (config_.deblocking_idc != kDeblockingDisabled) {
        H264DeblockingFilter(width_mbs_, height_mbs_, ctx.qp, config_.alpha_offset_div2 * 2,
                             config_.beta_offset_div2 * 2, config_.deblocking_idc != kDeblockingSkipSliceEdges)
            .Apply(reconstruction, kinds, slice_first);
    }
    out.refresh_next = frame.idr ? 0u : (frame.refresh_first % total + frame.refresh_count) % total;
    return out;
}

uint32_t H264Encoder::ByteCountSliceEnd(const SliceContext& ctx, uint32_t first) const {
    const uint32_t total = MbCount();
    auto           fits  = [&](uint32_t end) { return SliceNal(ctx, first, end).size() <= config_.slice_size; };
    uint32_t       lo    = first + 1u;
    Decide(ctx, first, lo);
    if (!fits(lo)) return lo;
    uint32_t span = 1u;
    uint32_t hi   = 0u;
    while (lo < total) {
        span *= 2u;
        const uint32_t probe = std::min(total, first + span);
        Decide(ctx, first, probe);
        if (!fits(probe)) {
            hi = probe;
            break;
        }
        lo = probe;
    }
    if (hi == 0u) return lo;
    while (hi - lo > 1u) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (fits(mid)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

std::vector<uint8_t> H264Encoder::SliceNal(const SliceContext& ctx, uint32_t first, uint32_t end) const {
    MsbBitWriter rbsp;
    WriteSliceHeader(rbsp, *ctx.frame, first, ctx.qp);
    const H264SliceDataWriter slice_data(width_mbs_, first, end);
    if (config_.cabac) {
        slice_data.WriteCabac(rbsp, *ctx.kinds, *ctx.recon, ctx.frame->idr, config_.cabac_init_idc, ctx.qp);
    } else {
        slice_data.WriteCavlc(rbsp, *ctx.kinds, *ctx.recon, ctx.frame->idr);
    }
    std::vector<uint8_t> nal;
    AppendNal(nal, kNalRefIdcReference, ctx.frame->idr ? kNalSliceIdr : kNalSliceNonIdr, rbsp.Bytes());
    return nal;
}

void H264Encoder::WriteSliceHeader(MsbBitWriter& rbsp, const H264FrameParams& frame, uint32_t first,
                                   uint32_t qp) const {
    rbsp.PutUe(first);
    rbsp.PutUe(frame.idr ? kSliceTypeI : kSliceTypeP);
    rbsp.PutUe(0u);
    rbsp.Put(frame.frame_num, kLog2MaxFrameNumMinus4 + 4u);
    if (frame.idr) {
        rbsp.PutUe(frame.idr_pic_id);
        rbsp.Put(0u, 1u);
        rbsp.Put(0u, 1u);
    } else {
        rbsp.Put(0u, 1u);
        rbsp.Put(0u, 1u);
        rbsp.Put(0u, 1u);
    }
    if (config_.cabac && !frame.idr) rbsp.PutUe(config_.cabac_init_idc);
    rbsp.PutSe(static_cast<int32_t>(qp) - kPicInitQp);
    rbsp.PutUe(config_.deblocking_idc);
    if (config_.deblocking_idc != kDeblockingDisabled) {
        rbsp.PutSe(config_.alpha_offset_div2);
        rbsp.PutSe(config_.beta_offset_div2);
    }
}

bool H264Encoder::Refreshed(const H264FrameParams& frame, uint32_t addr) const {
    const uint32_t total = MbCount();
    return frame.refresh_count != 0u && (addr + total - frame.refresh_first % total) % total < frame.refresh_count;
}

void H264Encoder::Decide(const SliceContext& ctx, uint32_t first, uint32_t end) const {
    const H264Picture& input = *ctx.input;
    H264Picture&       recon = *ctx.recon;
    for (uint32_t addr = first; addr < end; ++addr) {
        const uint32_t mbx      = addr % width_mbs_;
        const uint32_t mby      = addr / width_mbs_;
        const bool     has_left = mbx > 0u && addr - 1u >= first;
        const bool     has_top  = mby > 0u && addr - width_mbs_ >= first;
        H264MbKind&    kind     = (*ctx.kinds)[addr];
        if (!ctx.frame->idr && !Refreshed(*ctx.frame, addr) && SameAsReference(input, *ctx.reference, mbx, mby)) {
            kind = H264MbKind::Skip;
            CopyMacroblock(*ctx.reference, recon, mbx, mby, uint8_t{0});
        } else if (DcMatches(input, recon, mbx, mby, has_left, has_top)) {
            kind = H264MbKind::Dc;
            FillDc(recon, mbx, mby, has_left, has_top);
        } else {
            kind = H264MbKind::Pcm;
            CopyMacroblock(input, recon, mbx, mby,
                           config_.profile_idc == kH264ProfileIdcHigh ? uint8_t{0} : kMinPcmSample);
        }
    }
}

bool H264Encoder::SameAsReference(const H264Picture& input, const H264Picture& reference, uint32_t mbx,
                                  uint32_t mby) const {
    for (uint32_t y = 0; y < kMbSize; ++y) {
        const size_t row = static_cast<size_t>(mby * kMbSize + y) * input.width + mbx * kMbSize;
        if (!std::equal(input.y.begin() + row, input.y.begin() + row + kMbSize, reference.y.begin() + row)) {
            return false;
        }
    }
    const uint32_t cstride = input.width / 2u;
    for (uint32_t y = 0; y < kChromaMbSize; ++y) {
        const size_t row = static_cast<size_t>(mby * kChromaMbSize + y) * cstride + mbx * kChromaMbSize;
        if (!std::equal(input.cb.begin() + row, input.cb.begin() + row + kChromaMbSize, reference.cb.begin() + row) ||
            !std::equal(input.cr.begin() + row, input.cr.begin() + row + kChromaMbSize, reference.cr.begin() + row)) {
            return false;
        }
    }
    return true;
}

uint32_t H264Encoder::LumaDc(const H264Picture& pic, uint32_t mbx, uint32_t mby, bool has_left, bool has_top) {
    const uint32_t x0   = mbx * kMbSize;
    const uint32_t y0   = mby * kMbSize;
    uint32_t       top  = 0u;
    uint32_t       left = 0u;
    for (uint32_t i = 0; i < kMbSize; ++i) {
        if (has_top) top += pic.y[static_cast<size_t>(y0 - 1u) * pic.width + x0 + i];
        if (has_left) left += pic.y[static_cast<size_t>(y0 + i) * pic.width + x0 - 1u];
    }
    if (has_left && has_top) return (top + left + 16u) >> 5;
    if (has_left) return (left + 8u) >> 4;
    if (has_top) return (top + 8u) >> 4;
    return kMidSample;
}

uint32_t H264Encoder::ChromaDc(const std::vector<uint8_t>& plane, uint32_t stride, uint32_t mbx, uint32_t mby,
                               uint32_t xo, uint32_t yo, bool has_left, bool has_top) {
    const uint32_t x0   = mbx * kChromaMbSize + xo;
    const uint32_t y0   = mby * kChromaMbSize + yo;
    uint32_t       top  = 0u;
    uint32_t       left = 0u;
    for (uint32_t i = 0; i < kChromaBlock; ++i) {
        if (has_top) top += plane[static_cast<size_t>(y0 - 1u - yo) * stride + x0 + i];
        if (has_left) left += plane[static_cast<size_t>(y0 + i) * stride + x0 - 1u - xo];
    }
    const bool corner = (xo == 0u && yo == 0u) || (xo > 0u && yo > 0u);
    if (corner) {
        if (has_top && has_left) return (top + left + 4u) >> 3;
        if (has_left) return (left + 2u) >> 2;
        if (has_top) return (top + 2u) >> 2;
        return kMidSample;
    }
    if (xo > 0u) {
        if (has_top) return (top + 2u) >> 2;
        if (has_left) return (left + 2u) >> 2;
        return kMidSample;
    }
    if (has_left) return (left + 2u) >> 2;
    if (has_top) return (top + 2u) >> 2;
    return kMidSample;
}

bool H264Encoder::DcMatches(const H264Picture& input, const H264Picture& recon, uint32_t mbx, uint32_t mby,
                            bool has_left, bool has_top) const {
    const uint32_t luma = LumaDc(recon, mbx, mby, has_left, has_top);
    for (uint32_t y = 0; y < kMbSize; ++y) {
        const size_t row = static_cast<size_t>(mby * kMbSize + y) * input.width + mbx * kMbSize;
        for (uint32_t x = 0; x < kMbSize; ++x) {
            if (input.y[row + x] != luma) return false;
        }
    }
    const uint32_t cstride = input.width / 2u;
    for (uint32_t yo = 0; yo < kChromaMbSize; yo += kChromaBlock) {
        for (uint32_t xo = 0; xo < kChromaMbSize; xo += kChromaBlock) {
            const uint32_t pcb = ChromaDc(recon.cb, cstride, mbx, mby, xo, yo, has_left, has_top);
            const uint32_t pcr = ChromaDc(recon.cr, cstride, mbx, mby, xo, yo, has_left, has_top);
            for (uint32_t y = 0; y < kChromaBlock; ++y) {
                const size_t row = static_cast<size_t>(mby * kChromaMbSize + yo + y) * cstride + mbx * kChromaMbSize + xo;
                for (uint32_t x = 0; x < kChromaBlock; ++x) {
                    if (input.cb[row + x] != pcb || input.cr[row + x] != pcr) return false;
                }
            }
        }
    }
    return true;
}

void H264Encoder::FillDc(H264Picture& recon, uint32_t mbx, uint32_t mby, bool has_left, bool has_top) const {
    const uint8_t luma = static_cast<uint8_t>(LumaDc(recon, mbx, mby, has_left, has_top));
    for (uint32_t y = 0; y < kMbSize; ++y) {
        const size_t row = static_cast<size_t>(mby * kMbSize + y) * recon.width + mbx * kMbSize;
        std::fill_n(recon.y.begin() + row, kMbSize, luma);
    }
    const uint32_t cstride = recon.width / 2u;
    for (uint32_t yo = 0; yo < kChromaMbSize; yo += kChromaBlock) {
        for (uint32_t xo = 0; xo < kChromaMbSize; xo += kChromaBlock) {
            const auto pcb = static_cast<uint8_t>(ChromaDc(recon.cb, cstride, mbx, mby, xo, yo, has_left, has_top));
            const auto pcr = static_cast<uint8_t>(ChromaDc(recon.cr, cstride, mbx, mby, xo, yo, has_left, has_top));
            for (uint32_t y = 0; y < kChromaBlock; ++y) {
                const size_t row = static_cast<size_t>(mby * kChromaMbSize + yo + y) * cstride + mbx * kChromaMbSize + xo;
                std::fill_n(recon.cb.begin() + row, kChromaBlock, pcb);
                std::fill_n(recon.cr.begin() + row, kChromaBlock, pcr);
            }
        }
    }
}

void H264Encoder::CopyMacroblock(const H264Picture& source, H264Picture& recon, uint32_t mbx, uint32_t mby,
                                 uint8_t floor) {
    for (uint32_t y = 0; y < kMbSize; ++y) {
        const size_t row = static_cast<size_t>(mby * kMbSize + y) * source.width + mbx * kMbSize;
        for (uint32_t x = 0; x < kMbSize; ++x) recon.y[row + x] = std::max(source.y[row + x], floor);
    }
    const uint32_t cstride = source.width / 2u;
    for (uint32_t y = 0; y < kChromaMbSize; ++y) {
        const size_t row = static_cast<size_t>(mby * kChromaMbSize + y) * cstride + mbx * kChromaMbSize;
        for (uint32_t x = 0; x < kChromaMbSize; ++x) {
            recon.cb[row + x] = std::max(source.cb[row + x], floor);
            recon.cr[row + x] = std::max(source.cr[row + x], floor);
        }
    }
}

void H264Encoder::AppendNal(std::vector<uint8_t>& out, uint32_t nal_ref_idc, uint32_t nal_unit_type,
                            const std::vector<uint8_t>& rbsp) {
    out.insert(out.end(), std::begin(kStartCode), std::end(kStartCode));
    out.push_back(static_cast<uint8_t>((nal_ref_idc << 5) | nal_unit_type));
    uint32_t zeros = 0u;
    for (uint8_t byte : rbsp) {
        if (zeros >= 2u && byte <= kEmulationPrevention) {
            out.push_back(kEmulationPrevention);
            zeros = 0u;
        }
        out.push_back(byte);
        zeros = byte == 0u ? zeros + 1u : 0u;
    }
}

}
