#pragma once

#include "h264_picture.h"

#include <cstdint>
#include <vector>

namespace cerfcore {

class MsbBitWriter;

inline constexpr uint32_t kH264ProfileIdcBaseline = 66u;
inline constexpr uint32_t kH264ProfileIdcMain     = 77u;
inline constexpr uint32_t kH264ProfileIdcHigh     = 100u;

enum class H264SliceMode : uint8_t { Single, MbCount, ByteCount };

struct H264StreamConfig {
    uint32_t      width             = 0;
    uint32_t      height            = 0;
    uint32_t      profile_idc       = 0;
    uint32_t      level_idc         = 0;
    bool          level_1b          = false;
    bool          constraint_set1   = false;
    bool          cabac             = false;
    uint32_t      cabac_init_idc    = 0;
    uint32_t      deblocking_idc    = 0;
    int32_t       alpha_offset_div2 = 0;
    int32_t       beta_offset_div2  = 0;
    uint32_t      i_qp              = 0;
    uint32_t      p_qp              = 0;
    H264SliceMode slice_mode        = H264SliceMode::Single;
    uint32_t      slice_size        = 0;
};

struct H264FrameParams {
    bool     idr           = false;
    uint32_t frame_num     = 0;
    uint32_t idr_pic_id    = 0;
    uint32_t refresh_first = 0;
    uint32_t refresh_count = 0;
};

struct H264EncodedFrame {
    std::vector<uint8_t>  bytes;
    std::vector<uint32_t> slice_bytes;
    uint32_t              refresh_next = 0;
};

class H264Encoder {
public:
    explicit H264Encoder(const H264StreamConfig& config);

    uint32_t WidthMbs() const { return width_mbs_; }
    uint32_t HeightMbs() const { return height_mbs_; }
    uint32_t MbCount() const { return width_mbs_ * height_mbs_; }

    std::vector<uint8_t> SequenceHeader() const;
    H264EncodedFrame     EncodeFrame(const H264Picture& input, H264Picture& reconstruction,
                                     const H264FrameParams& frame) const;

private:
    struct SliceContext {
        const H264Picture*       input     = nullptr;
        const H264Picture*       reference = nullptr;
        H264Picture*             recon     = nullptr;
        std::vector<H264MbKind>* kinds     = nullptr;
        const H264FrameParams*   frame     = nullptr;
        uint32_t                 qp        = 0;
    };

    uint32_t             ByteCountSliceEnd(const SliceContext& ctx, uint32_t first) const;
    std::vector<uint8_t> SliceNal(const SliceContext& ctx, uint32_t first, uint32_t end) const;
    void                 WriteSliceHeader(MsbBitWriter& rbsp, const H264FrameParams& frame, uint32_t first,
                                          uint32_t qp) const;
    void                 Decide(const SliceContext& ctx, uint32_t first, uint32_t end) const;
    bool                 Refreshed(const H264FrameParams& frame, uint32_t addr) const;
    bool DcMatches(const H264Picture& input, const H264Picture& recon, uint32_t mbx, uint32_t mby, bool has_left,
                   bool has_top) const;
    void FillDc(H264Picture& recon, uint32_t mbx, uint32_t mby, bool has_left, bool has_top) const;
    static void CopyMacroblock(const H264Picture& source, H264Picture& recon, uint32_t mbx, uint32_t mby,
                               uint8_t floor);
    bool SameAsReference(const H264Picture& input, const H264Picture& reference, uint32_t mbx,
                         uint32_t mby) const;
    static uint32_t LumaDc(const H264Picture& pic, uint32_t mbx, uint32_t mby, bool has_left, bool has_top);
    static uint32_t ChromaDc(const std::vector<uint8_t>& plane, uint32_t stride, uint32_t mbx, uint32_t mby,
                             uint32_t xo, uint32_t yo, bool has_left, bool has_top);
    static void     AppendNal(std::vector<uint8_t>& out, uint32_t nal_ref_idc, uint32_t nal_unit_type,
                              const std::vector<uint8_t>& rbsp);

    H264StreamConfig config_;
    uint32_t         width_mbs_  = 0;
    uint32_t         height_mbs_ = 0;
};

}
