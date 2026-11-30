#pragma once

#include "h264_picture.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cerfcore {

class H264DeblockingFilter {
public:
    H264DeblockingFilter(uint32_t width_mbs, uint32_t height_mbs, uint32_t slice_qp, int32_t filter_offset_a,
                         int32_t filter_offset_b, bool filter_slice_edges);

    void Apply(H264Picture& pic, const std::vector<H264MbKind>& kinds,
               const std::vector<uint32_t>& slice_first) const;

private:
    struct EdgeParams {
        uint32_t bs    = 0;
        int      alpha = 0;
        int      beta  = 0;
        int      tc0   = 0;
    };

    void       FilterMacroblock(H264Picture& pic, const std::vector<H264MbKind>& kinds,
                                const std::vector<uint32_t>& slice_first, uint32_t mbx, uint32_t mby) const;
    void       FilterPlane(std::vector<uint8_t>& plane, uint32_t stride, uint32_t mb_size, uint32_t mbx, uint32_t mby,
                           H264MbKind cur, const H264MbKind* left, const H264MbKind* top, bool chroma) const;
    EdgeParams Params(uint32_t bs, uint32_t qp_p, uint32_t qp_q) const;
    uint32_t   PlaneQp(H264MbKind kind, bool chroma) const;

    static void FilterLine(uint8_t* q0, ptrdiff_t across, const EdgeParams& e, bool chroma);

    uint32_t width_mbs_       = 0;
    uint32_t height_mbs_      = 0;
    uint32_t slice_qp_        = 0;
    int32_t  filter_offset_a_ = 0;
    int32_t  filter_offset_b_ = 0;
    bool     filter_slice_edges_ = true;
};

}
