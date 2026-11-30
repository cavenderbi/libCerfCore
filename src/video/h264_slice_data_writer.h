#pragma once

#include "h264_picture.h"

#include <cstdint>
#include <vector>

namespace cerfcore {

class MsbBitWriter;

class H264SliceDataWriter {
public:
    H264SliceDataWriter(uint32_t width_mbs, uint32_t first_mb, uint32_t end_mb)
        : width_mbs_(width_mbs), first_mb_(first_mb), end_mb_(end_mb) {}

    void WriteCavlc(MsbBitWriter& rbsp, const std::vector<H264MbKind>& kinds, const H264Picture& recon,
                    bool intra_slice) const;
    void WriteCabac(MsbBitWriter& rbsp, const std::vector<H264MbKind>& kinds, const H264Picture& recon,
                    bool intra_slice, uint32_t cabac_init_idc, uint32_t slice_qp) const;

private:
    const H264MbKind* Left(const std::vector<H264MbKind>& kinds, uint32_t addr) const;
    const H264MbKind* Above(const std::vector<H264MbKind>& kinds, uint32_t addr) const;
    void     WritePcmSamples(MsbBitWriter& rbsp, const H264Picture& recon, uint32_t mbx, uint32_t mby) const;
    uint32_t CavlcDcNc(const std::vector<H264MbKind>& kinds, uint32_t addr) const;

    uint32_t width_mbs_ = 0;
    uint32_t first_mb_  = 0;
    uint32_t end_mb_    = 0;
};

}
