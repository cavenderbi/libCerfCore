#include "msm8255_vidc_frame_store.h"

#include "msm8255_id.h"
#include "msm8255_vidc_regs.h"
#include "../../host/host_video_decoder.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/lcd/qcom_tile_layout.h>

#include <algorithm>
#include <cstring>

namespace cerfcore {

namespace {

using namespace msm8255_vidc;

constexpr uint32_t kMacroblockAlign      = 16u;
constexpr uint32_t kFieldPairAlign       = 32u;
constexpr uint32_t kTilePlaneAlign       = 8192u;

constexpr uint32_t AlignUp(uint32_t value, uint32_t grid) { return (value + grid - 1u) / grid * grid; }

}

bool Msm8255VidcFrameStore::ShouldRegister() { return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255; }

std::optional<Msm8255VidcFrameLayout> Msm8255VidcFrameStore::Layout(uint32_t memory_model, uint32_t width,
                                                                    uint32_t height, bool field_rows) {
    const uint32_t stride = AlignUp(width, kMacroblockAlign);
    const uint32_t rows   = AlignUp(height, field_rows ? kFieldPairAlign : kMacroblockAlign);
    Msm8255VidcFrameLayout l;
    if (memory_model == kMemStructLinear) {
        l.stride        = stride;
        l.luma_rows     = rows;
        l.chroma_rows   = rows / 2u;
        l.chroma_offset = stride * rows;
        l.total_bytes   = stride * rows + stride * rows / 2u;
        return l;
    }
    if (memory_model == kMemStructTile64x32) {
        l.tiled         = true;
        l.stride        = AlignUp(stride, qcom_tile::kStrideAlign);
        l.luma_rows     = AlignUp(rows, qcom_tile::kHeight);
        l.chroma_rows   = AlignUp(rows / 2u, qcom_tile::kHeight);
        l.chroma_offset = AlignUp(l.stride * l.luma_rows, kTilePlaneAlign);
        l.total_bytes   = l.chroma_offset + AlignUp(l.stride * l.chroma_rows, kTilePlaneAlign);
        return l;
    }
    return std::nullopt;
}

void Msm8255VidcFrameStore::Write(const HostVideoPicture& picture, const Msm8255VidcFrameLayout& layout,
                                  uint32_t luma_address) {
    auto& mem = emu_.Get<EmulatedMemory>();
    const uint32_t luma_bytes   = layout.chroma_offset;
    const uint32_t chroma_bytes = layout.total_bytes - layout.chroma_offset;
    plane_.resize(luma_bytes);
    mem.CopyOut(luma_address, plane_.data(), luma_bytes);
    Place(picture.y, picture.width, picture.height, layout.stride, layout.luma_rows, layout.tiled, plane_);
    mem.CopyIn(luma_address, plane_.data(), luma_bytes);

    const uint32_t chroma_w = picture.ChromaWidth(), chroma_h = picture.ChromaHeight();
    chroma_.resize(size_t(chroma_w) * 2u * chroma_h);
    for (size_t i = 0; i < size_t(chroma_w) * chroma_h; ++i) {
        chroma_[2u * i]      = picture.cb[i];
        chroma_[2u * i + 1u] = picture.cr[i];
    }
    plane_.resize(chroma_bytes);
    mem.CopyOut(luma_address + layout.chroma_offset, plane_.data(), chroma_bytes);
    Place(chroma_, chroma_w * 2u, chroma_h, layout.stride, layout.chroma_rows, layout.tiled, plane_);
    mem.CopyIn(luma_address + layout.chroma_offset, plane_.data(), chroma_bytes);
}

void Msm8255VidcFrameStore::Place(const std::vector<uint8_t>& rows, uint32_t width, uint32_t height, uint32_t stride,
                                  uint32_t plane_rows, bool tiled, std::vector<uint8_t>& plane) const {
    const uint32_t cols = qcom_tile::Columns(stride), tile_rows = qcom_tile::Rows(plane_rows);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* src = rows.data() + size_t(y) * width;
        if (!tiled) {
            std::memcpy(plane.data() + size_t(y) * stride, src, width);
            continue;
        }
        for (uint32_t x = 0; x < width; x += qcom_tile::kWidth) {
            const uint32_t run = std::min(width - x, qcom_tile::kWidth);
            std::memcpy(plane.data() + qcom_tile::Offset(x, y, cols, tile_rows), src + x, run);
        }
    }
}

REGISTER_SERVICE(Msm8255VidcFrameStore);

}
