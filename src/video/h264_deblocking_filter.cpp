#include "h264_deblocking_filter.h"

#include <algorithm>
#include <cstdlib>

namespace cerfcore {

namespace {

constexpr uint32_t kLumaMbSize      = 16u;
constexpr uint32_t kChromaMbSize    = 8u;
constexpr uint32_t kEdgeSpacing     = 4u;
constexpr uint32_t kMaxIndex        = 51u;
constexpr uint32_t kChromaQpTableAt = 30u;
constexpr uint32_t kStrongBs        = 4u;
constexpr uint32_t kIntraInternalBs = 3u;
constexpr uint32_t kPcmQp           = 0u;

constexpr uint8_t kAlpha[52] = {
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,   0,   0,   0,   0,   4,   4,   5,   6,   7,   8,   9,   10, 12, 13,
    15, 17, 20, 22, 25, 28, 32, 36, 40, 45, 50, 56, 63, 71, 80, 90, 101, 113, 127, 144, 162, 182, 203, 226, 255, 255,
};

constexpr uint8_t kBeta[52] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0,  0,  0,  0,  0,  0,  0,  0,  2,  2,  2,  3,  3,  3,  3,  4,  4,  4,
    6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 18,
};

constexpr uint8_t kTc0[3][52] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1,
     1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 6, 7, 8, 9, 10, 11, 13},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1,
     1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 5, 5, 6, 7, 8, 8, 10, 11, 12, 13, 15, 17},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
     1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 6, 7, 8, 9, 10, 11, 13, 14, 16, 18, 20, 23, 25},
};

constexpr uint8_t kChromaQpHigh[22] = {29, 30, 31, 32, 32, 33, 34, 34, 35, 35, 36,
                                       36, 37, 37, 37, 38, 38, 38, 39, 39, 39, 39};

uint8_t Clip1(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }

bool IsIntra(H264MbKind kind) { return kind != H264MbKind::Skip; }

}

H264DeblockingFilter::H264DeblockingFilter(uint32_t width_mbs, uint32_t height_mbs, uint32_t slice_qp,
                                           int32_t filter_offset_a, int32_t filter_offset_b, bool filter_slice_edges)
    : width_mbs_(width_mbs),
      height_mbs_(height_mbs),
      slice_qp_(slice_qp),
      filter_offset_a_(filter_offset_a),
      filter_offset_b_(filter_offset_b),
      filter_slice_edges_(filter_slice_edges) {}

void H264DeblockingFilter::Apply(H264Picture& pic, const std::vector<H264MbKind>& kinds,
                                 const std::vector<uint32_t>& slice_first) const {
    for (uint32_t mby = 0; mby < height_mbs_; ++mby) {
        for (uint32_t mbx = 0; mbx < width_mbs_; ++mbx) FilterMacroblock(pic, kinds, slice_first, mbx, mby);
    }
}

void H264DeblockingFilter::FilterMacroblock(H264Picture& pic, const std::vector<H264MbKind>& kinds,
                                            const std::vector<uint32_t>& slice_first, uint32_t mbx,
                                            uint32_t mby) const {
    const size_t      at        = static_cast<size_t>(mby) * width_mbs_ + mbx;
    const H264MbKind  cur       = kinds[at];
    const bool        has_left  = mbx > 0u && (filter_slice_edges_ || slice_first[at - 1u] == slice_first[at]);
    const bool        has_top   = mby > 0u && (filter_slice_edges_ || slice_first[at - width_mbs_] == slice_first[at]);
    const H264MbKind* left      = has_left ? &kinds[at - 1u] : nullptr;
    const H264MbKind* top       = has_top ? &kinds[at - width_mbs_] : nullptr;
    FilterPlane(pic.y, pic.width, kLumaMbSize, mbx, mby, cur, left, top, false);
    FilterPlane(pic.cb, pic.width / 2u, kChromaMbSize, mbx, mby, cur, left, top, true);
    FilterPlane(pic.cr, pic.width / 2u, kChromaMbSize, mbx, mby, cur, left, top, true);
}

void H264DeblockingFilter::FilterPlane(std::vector<uint8_t>& plane, uint32_t stride, uint32_t mb_size, uint32_t mbx,
                                       uint32_t mby, H264MbKind cur, const H264MbKind* left, const H264MbKind* top,
                                       bool chroma) const {
    const uint32_t x0       = mbx * mb_size;
    const uint32_t y0       = mby * mb_size;
    const uint32_t qp_cur   = PlaneQp(cur, chroma);
    const uint32_t internal = IsIntra(cur) ? kIntraInternalBs : 0u;
    for (uint32_t pass = 0; pass < 2u; ++pass) {
        const bool        vertical  = pass == 0u;
        const H264MbKind* neighbour = vertical ? left : top;
        for (uint32_t edge = 0; edge < mb_size; edge += kEdgeSpacing) {
            EdgeParams e;
            if (edge == 0u) {
                if (neighbour == nullptr) continue;
                const bool intra = IsIntra(cur) || IsIntra(*neighbour);
                e = Params(intra ? kStrongBs : 0u, PlaneQp(*neighbour, chroma), qp_cur);
            } else {
                e = Params(internal, qp_cur, qp_cur);
            }
            if (e.bs == 0u) continue;
            for (uint32_t k = 0; k < mb_size; ++k) {
                const uint32_t x = vertical ? x0 + edge : x0 + k;
                const uint32_t y = vertical ? y0 + k : y0 + edge;
                FilterLine(plane.data() + static_cast<size_t>(y) * stride + x,
                           vertical ? 1 : static_cast<ptrdiff_t>(stride), e, chroma);
            }
        }
    }
}

uint32_t H264DeblockingFilter::PlaneQp(H264MbKind kind, bool chroma) const {
    const uint32_t qp_y = kind == H264MbKind::Pcm ? kPcmQp : slice_qp_;
    if (!chroma || qp_y < kChromaQpTableAt) return qp_y;
    return kChromaQpHigh[std::min(qp_y, kMaxIndex) - kChromaQpTableAt];
}

H264DeblockingFilter::EdgeParams H264DeblockingFilter::Params(uint32_t bs, uint32_t qp_p, uint32_t qp_q) const {
    const int  qp_av   = static_cast<int>((qp_p + qp_q + 1u) >> 1);
    const auto index_a = static_cast<uint32_t>(std::clamp(qp_av + filter_offset_a_, 0, static_cast<int>(kMaxIndex)));
    const auto index_b = static_cast<uint32_t>(std::clamp(qp_av + filter_offset_b_, 0, static_cast<int>(kMaxIndex)));
    EdgeParams e;
    e.bs    = bs;
    e.alpha = kAlpha[index_a];
    e.beta  = kBeta[index_b];
    e.tc0   = bs > 0u && bs < kStrongBs ? kTc0[bs - 1u][index_a] : 0;
    return e;
}

void H264DeblockingFilter::FilterLine(uint8_t* q0, ptrdiff_t across, const EdgeParams& e, bool chroma) {
    const int p0 = q0[-across];
    const int p1 = q0[-2 * across];
    const int s0 = q0[0];
    const int q1 = q0[across];
    if (std::abs(p0 - s0) >= e.alpha || std::abs(p1 - p0) >= e.beta || std::abs(q1 - s0) >= e.beta) return;
    if (chroma) {
        if (e.bs < kStrongBs) {
            const int tc    = e.tc0 + 1;
            const int delta = std::clamp((((s0 - p0) << 2) + (p1 - q1) + 4) >> 3, -tc, tc);
            q0[-across]     = Clip1(p0 + delta);
            q0[0]           = Clip1(s0 - delta);
        } else {
            q0[-across] = static_cast<uint8_t>((2 * p1 + p0 + q1 + 2) >> 2);
            q0[0]       = static_cast<uint8_t>((2 * q1 + s0 + p1 + 2) >> 2);
        }
        return;
    }
    const int p2 = q0[-3 * across];
    const int q2 = q0[2 * across];
    const int ap = std::abs(p2 - p0);
    const int aq = std::abs(q2 - s0);
    if (e.bs < kStrongBs) {
        const int tc    = e.tc0 + (ap < e.beta ? 1 : 0) + (aq < e.beta ? 1 : 0);
        const int delta = std::clamp((((s0 - p0) << 2) + (p1 - q1) + 4) >> 3, -tc, tc);
        q0[-across]     = Clip1(p0 + delta);
        q0[0]           = Clip1(s0 - delta);
        const int mid   = (p0 + s0 + 1) >> 1;
        if (ap < e.beta) q0[-2 * across] = static_cast<uint8_t>(p1 + std::clamp((p2 + mid - (p1 << 1)) >> 1, -e.tc0, e.tc0));
        if (aq < e.beta) q0[across] = static_cast<uint8_t>(q1 + std::clamp((q2 + mid - (q1 << 1)) >> 1, -e.tc0, e.tc0));
        return;
    }
    const int strong = (e.alpha >> 2) + 2;
    const int p3     = q0[-4 * across];
    const int q3     = q0[3 * across];
    if (ap < e.beta && std::abs(p0 - s0) < strong) {
        q0[-across]     = static_cast<uint8_t>((p2 + 2 * p1 + 2 * p0 + 2 * s0 + q1 + 4) >> 3);
        q0[-2 * across] = static_cast<uint8_t>((p2 + p1 + p0 + s0 + 2) >> 2);
        q0[-3 * across] = static_cast<uint8_t>((2 * p3 + 3 * p2 + p1 + p0 + s0 + 4) >> 3);
    } else {
        q0[-across] = static_cast<uint8_t>((2 * p1 + p0 + q1 + 2) >> 2);
    }
    if (aq < e.beta && std::abs(p0 - s0) < strong) {
        q0[0]          = static_cast<uint8_t>((p1 + 2 * p0 + 2 * s0 + 2 * q1 + q2 + 4) >> 3);
        q0[across]     = static_cast<uint8_t>((p0 + s0 + q1 + q2 + 2) >> 2);
        q0[2 * across] = static_cast<uint8_t>((2 * q3 + 3 * q2 + q1 + s0 + p0 + 4) >> 3);
    } else {
        q0[0] = static_cast<uint8_t>((2 * q1 + s0 + p1 + 2) >> 2);
    }
}

}
