#include "msm8255_pixel_format.h"

#include "msm8255_id.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>

namespace cerfcore {

namespace {

using namespace msm8255_pixel_format;

constexpr uint32_t kFormatModeled = 0xFFu | kFormatAlphaEnable | (3u << kFormatCppShift) |
                                    (3u << kFormatUnpackShift) | kFormatTight | kFormatAlignMsb |
                                    (3u << kFormatPlanesShift) | kFormatSolidFill |
                                    (3u << kFormatChromaShift) | (3u << kFormatFrameShift);
constexpr uint32_t kFrameLinear       = 0u;
constexpr uint32_t kFrameTileYcbcr420 = 2u;
constexpr uint32_t kChroma420         = 3u;
constexpr uint32_t kLumaPerUnit       = 2u;

}

REGISTER_SERVICE(Msm8255PixelFormat);

bool Msm8255PixelFormat::ShouldRegister() {
    return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
}

PlaneLayout Msm8255PixelFormat::Decode(uint32_t format, uint32_t unpack, const char* unit, uint32_t index) {
    auto& fatal = emu_.Get<Fatal>();
    PlaneLayout l{};
    l.planes   = (format >> kFormatPlanesShift) & 3u;
    const uint32_t chroma = (format >> kFormatChromaShift) & 3u;
    l.chroma_h = (chroma == 1u || chroma == 3u) ? 1u : 0u;
    l.chroma_v = (chroma == 2u || chroma == 3u) ? 1u : 0u;
    const uint32_t cpp = ((format >> kFormatCppShift) & 3u) + 1u;
    l.elements = ((format >> kFormatUnpackShift) & 3u) + 1u;
    l.alpha    = (format & kFormatAlphaEnable) != 0u;
    const uint32_t frame = (format >> kFormatFrameShift) & 3u;
    l.tiled    = frame == kFrameTileYcbcr420;
    if ((format & ~kFormatModeled) != 0u || l.planes == 3u ||
        (frame != kFrameLinear && (!l.tiled || l.planes != kPlanesPseudoPlanar || chroma != kChroma420)) ||
        (l.planes == kPlanesInterleaved && l.chroma_v != 0u)) {
        fatal.Die("msm8255 %s %u: format %08X is not modeled", unit, index, format);
    }
    const bool shared_chroma = l.planes == kPlanesInterleaved && l.chroma_h != 0u;
    l.unit = cpp << (shared_chroma ? 1u : 0u);
    uint32_t luma_seen = 0u;
    const std::array<uint32_t, 4> bits = {kBpcBits[format & 3u], kBpcBits[(format >> 2) & 3u],
                                          kBpcBits[(format >> 4) & 3u],
                                          kBpcAlphaBits[(format >> 6) & 3u]};
    const bool tight = (format & kFormatTight) != 0u;
    uint32_t shift = 0u;
    for (uint32_t i = 0; i < l.elements; ++i) {
        const uint32_t c = (unpack >> (8u * i)) & 0xFFu;
        if (c > kPlaneComponentAlpha) {
            fatal.Die("msm8255 %s %u: unpack pattern %08X", unit, index, unpack);
        }
        l.component[i] = c;
        l.bits[i]      = bits[c];
        l.pixel[i]     = shared_chroma && c == kPlaneComponentLuma ? luma_seen++ : kPlaneEveryPixel;
        if (tight) {
            l.shift[i] = shift;
            shift += bits[c];
        } else {
            l.shift[i] = 8u * i + ((format & kFormatAlignMsb) != 0u ? 8u - bits[c] : 0u);
            shift += 8u;
        }
    }
    const uint32_t packed_bytes = l.planes == kPlanesInterleaved ? l.unit : l.elements;
    if ((shared_chroma && luma_seen != kLumaPerUnit) ||
        (l.planes == kPlanesInterleaved ? shift != l.unit * 8u : shift > packed_bytes * 8u)) {
        fatal.Die("msm8255 %s %u: format %08X unpack %08X packs %u bits into %u bytes", unit, index, format,
                  unpack, shift, packed_bytes);
    }
    return l;
}

}
