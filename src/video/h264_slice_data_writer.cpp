#include "h264_slice_data_writer.h"

#include "h264_cabac_engine.h"
#include "../core/msb_bit_writer.h"

namespace cerfcore {

namespace {

constexpr uint32_t kMbSize       = 16u;
constexpr uint32_t kChromaMbSize = 8u;

constexpr uint32_t kMbTypeI16x16DcNoCbp = 3u;
constexpr uint32_t kMbTypeIPcm          = 25u;
constexpr uint32_t kPSliceIntraOffset   = 5u;
constexpr uint32_t kChromaPredDc        = 0u;
constexpr uint32_t kPcmNeighborCoeffs   = 16u;

constexpr uint32_t kCtxMbSkip            = 11u;
constexpr uint32_t kCtxMbTypeI           = 3u;
constexpr uint32_t kCtxMbTypeIBin2       = 6u;
constexpr uint32_t kCtxMbTypeIBin3       = 7u;
constexpr uint32_t kCtxMbTypeIBin4       = 9u;
constexpr uint32_t kCtxMbTypeIBin5       = 10u;
constexpr uint32_t kCtxMbTypePPrefix     = 14u;
constexpr uint32_t kCtxMbTypePSuffix     = 17u;
constexpr uint32_t kCtxMbTypePSuffixBin2 = 18u;
constexpr uint32_t kCtxMbTypePSuffixBin3 = 19u;
constexpr uint32_t kCtxMbTypePSuffixBin4 = 20u;
constexpr uint32_t kCtxMbTypePSuffixBin5 = 20u;
constexpr uint32_t kCtxQpDelta           = 60u;
constexpr uint32_t kCtxChromaPred        = 64u;
constexpr uint32_t kCtxCodedBlockLumaDc  = 85u;

void PutZeroCoeffToken(MsbBitWriter& rbsp, uint32_t nc) {
    if (nc < 2u) {
        rbsp.Put(0x1u, 1u);
    } else if (nc < 4u) {
        rbsp.Put(0x3u, 2u);
    } else if (nc < 8u) {
        rbsp.Put(0xFu, 4u);
    } else {
        rbsp.Put(0x3u, 6u);
    }
}

uint32_t DcCodedBlockCondition(const H264MbKind* neighbour) {
    if (neighbour == nullptr || *neighbour == H264MbKind::Pcm) return 1u;
    return 0u;
}

}

const H264MbKind* H264SliceDataWriter::Left(const std::vector<H264MbKind>& kinds, uint32_t addr) const {
    return addr % width_mbs_ > 0u && addr - 1u >= first_mb_ ? &kinds[addr - 1u] : nullptr;
}

const H264MbKind* H264SliceDataWriter::Above(const std::vector<H264MbKind>& kinds, uint32_t addr) const {
    return addr >= width_mbs_ && addr - width_mbs_ >= first_mb_ ? &kinds[addr - width_mbs_] : nullptr;
}

uint32_t H264SliceDataWriter::CavlcDcNc(const std::vector<H264MbKind>& kinds, uint32_t addr) const {
    const H264MbKind* a  = Left(kinds, addr);
    const H264MbKind* b  = Above(kinds, addr);
    const uint32_t    na = a != nullptr && *a == H264MbKind::Pcm ? kPcmNeighborCoeffs : 0u;
    const uint32_t    nb = b != nullptr && *b == H264MbKind::Pcm ? kPcmNeighborCoeffs : 0u;
    return a != nullptr && b != nullptr ? (na + nb + 1u) >> 1 : na + nb;
}

void H264SliceDataWriter::WriteCavlc(MsbBitWriter& rbsp, const std::vector<H264MbKind>& kinds,
                                     const H264Picture& recon, bool intra_slice) const {
    const uint32_t type_offset = intra_slice ? 0u : kPSliceIntraOffset;
    uint32_t       skip_run    = 0u;
    for (uint32_t addr = first_mb_; addr < end_mb_; ++addr) {
        const H264MbKind kind = kinds[addr];
        if (kind == H264MbKind::Skip) {
            ++skip_run;
            continue;
        }
        if (!intra_slice) {
            rbsp.PutUe(skip_run);
            skip_run = 0u;
        }
        if (kind == H264MbKind::Dc) {
            rbsp.PutUe(type_offset + kMbTypeI16x16DcNoCbp);
            rbsp.PutUe(kChromaPredDc);
            rbsp.PutSe(0);
            PutZeroCoeffToken(rbsp, CavlcDcNc(kinds, addr));
        } else {
            rbsp.PutUe(type_offset + kMbTypeIPcm);
            rbsp.AlignWithZeros();
            WritePcmSamples(rbsp, recon, addr % width_mbs_, addr / width_mbs_);
        }
    }
    if (!intra_slice && skip_run != 0u) rbsp.PutUe(skip_run);
    rbsp.PutTrailingBits();
}

void H264SliceDataWriter::WriteCabac(MsbBitWriter& rbsp, const std::vector<H264MbKind>& kinds,
                                     const H264Picture& recon, bool intra_slice, uint32_t cabac_init_idc,
                                     uint32_t slice_qp) const {
    while (!rbsp.Aligned()) rbsp.Put(1u, 1u);
    H264CabacEngine cabac(rbsp);
    cabac.InitContexts(intra_slice, cabac_init_idc, slice_qp);
    cabac.InitEncoder();
    for (uint32_t addr = first_mb_; addr < end_mb_; ++addr) {
        const uint32_t    mbx  = addr % width_mbs_;
        const uint32_t    mby  = addr / width_mbs_;
        const H264MbKind  kind = kinds[addr];
        const H264MbKind* a    = Left(kinds, addr);
        const H264MbKind* b    = Above(kinds, addr);
        if (!intra_slice) {
            const uint32_t inc = (a != nullptr && *a != H264MbKind::Skip ? 1u : 0u) +
                                 (b != nullptr && *b != H264MbKind::Skip ? 1u : 0u);
            cabac.EncodeDecision(kCtxMbSkip + inc, kind == H264MbKind::Skip ? 1u : 0u);
        }
        if (kind != H264MbKind::Skip) {
            if (intra_slice) {
                cabac.EncodeDecision(kCtxMbTypeI + (a != nullptr ? 1u : 0u) + (b != nullptr ? 1u : 0u), 1u);
            } else {
                cabac.EncodeDecision(kCtxMbTypePPrefix, 1u);
                cabac.EncodeDecision(kCtxMbTypePSuffix, 1u);
            }
            if (kind == H264MbKind::Pcm) {
                cabac.EncodeTerminate(1u);
                rbsp.AlignWithZeros();
                WritePcmSamples(rbsp, recon, mbx, mby);
                cabac.InitEncoder();
            } else {
                cabac.EncodeTerminate(0u);
                cabac.EncodeDecision(intra_slice ? kCtxMbTypeIBin2 : kCtxMbTypePSuffixBin2, 0u);
                cabac.EncodeDecision(intra_slice ? kCtxMbTypeIBin3 : kCtxMbTypePSuffixBin3, 0u);
                cabac.EncodeDecision(intra_slice ? kCtxMbTypeIBin4 : kCtxMbTypePSuffixBin4, 1u);
                cabac.EncodeDecision(intra_slice ? kCtxMbTypeIBin5 : kCtxMbTypePSuffixBin5, 0u);
                cabac.EncodeDecision(kCtxChromaPred, 0u);
                cabac.EncodeDecision(kCtxQpDelta, 0u);
                cabac.EncodeDecision(kCtxCodedBlockLumaDc + DcCodedBlockCondition(a) + 2u * DcCodedBlockCondition(b),
                                     0u);
            }
        }
        cabac.EncodeTerminate(addr + 1u == end_mb_ ? 1u : 0u);
    }
    rbsp.AlignWithZeros();
}

void H264SliceDataWriter::WritePcmSamples(MsbBitWriter& rbsp, const H264Picture& recon, uint32_t mbx,
                                          uint32_t mby) const {
    for (uint32_t y = 0; y < kMbSize; ++y) {
        rbsp.PutBytes(recon.y.data() + static_cast<size_t>(mby * kMbSize + y) * recon.width + mbx * kMbSize, kMbSize);
    }
    const uint32_t cstride = recon.width / 2u;
    for (const std::vector<uint8_t>* plane : {&recon.cb, &recon.cr}) {
        for (uint32_t y = 0; y < kChromaMbSize; ++y) {
            rbsp.PutBytes(plane->data() + static_cast<size_t>(mby * kChromaMbSize + y) * cstride + mbx * kChromaMbSize,
                          kChromaMbSize);
        }
    }
}

}
