#include "plane_pack.h"

#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>

#include <algorithm>

namespace cerfcore {

namespace {

uint32_t Narrow(uint8_t value, uint32_t bits) {
    return (uint32_t(value) >> (8u - bits)) & ((1u << bits) - 1u);
}

struct Span {
    uint32_t begin;
    uint32_t end;
};

Span Cover(uint32_t site, uint32_t shift, uint32_t origin, uint32_t count) {
    const uint32_t first = std::max(site << shift, origin);
    const uint32_t last  = std::min((site + 1u) << shift, origin + count);
    return {first - origin, last - origin};
}

uint8_t SiteValue(const std::vector<PlaneSample>& in, uint32_t w, Span xs, Span ys, bool average,
                  uint32_t component) {
    uint8_t PlaneSample::* const c = PlaneComponent(component);
    if (!average) return in[size_t(ys.begin) * w + xs.begin].*c;
    uint32_t sum = 0u;
    for (uint32_t y = ys.begin; y < ys.end; ++y)
        for (uint32_t x = xs.begin; x < xs.end; ++x) sum += in[size_t(y) * w + x].*c;
    const uint32_t count = (xs.end - xs.begin) * (ys.end - ys.begin);
    return static_cast<uint8_t>((sum + count / 2u) / count);
}

}

REGISTER_SERVICE(PlanePack);

void PlanePack::Pack(const PlaneSource& dst, bool chroma_average, const std::vector<PlaneSample>& in,
                     const PlaneMemoryWrite& write) {
    const PlaneLayout& l = dst.layout;
    const uint32_t w = dst.w, h = dst.h;
    const uint32_t ux0 = dst.x >> l.chroma_h, ux1 = (dst.x + w - 1u) >> l.chroma_h;
    if (l.planes == kPlanesInterleaved) {
        row_.resize(size_t(ux1 - ux0 + 1u) * l.unit);
        for (uint32_t y = 0; y < h; ++y) {
            const Span ys{y, y + 1u};
            for (uint32_t u = ux0; u <= ux1; ++u) {
                const Span xs = Cover(u, l.chroma_h, dst.x, w);
                uint64_t packed = 0u;
                for (uint32_t i = 0; i < l.elements; ++i) {
                    const uint32_t c = l.component[i];
                    uint8_t v;
                    if (l.pixel[i] != kPlaneEveryPixel) {
                        const uint32_t px = std::clamp((u << l.chroma_h) + l.pixel[i], dst.x + xs.begin,
                                                       dst.x + xs.end - 1u) - dst.x;
                        v = in[size_t(y) * w + px].*PlaneComponent(c);
                    } else {
                        v = SiteValue(in, w, xs, ys, chroma_average && l.chroma_h != 0u, c);
                    }
                    if (c == kPlaneComponentAlpha && !l.alpha) v = kPlaneAlphaOpaque;
                    packed |= uint64_t(Narrow(v, l.bits[i])) << l.shift[i];
                }
                cerf::le::PutN(row_.data() + size_t(u - ux0) * l.unit, packed, l.unit);
            }
            write(dst.base[0] + (dst.y + y) * dst.stride[0] + ux0 * l.unit, row_.data(),
                  static_cast<uint32_t>(row_.size()));
        }
        return;
    }
    row_.resize(w);
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) row_[x] = in[size_t(y) * w + x].c0;
        write(dst.base[0] + (dst.y + y) * dst.stride[0] + dst.x, row_.data(), w);
    }
    const uint32_t cy0 = dst.y >> l.chroma_v, cy1 = (dst.y + h - 1u) >> l.chroma_v;
    row_.resize(size_t(ux1 - ux0 + 1u) * l.elements);
    for (uint32_t cy = cy0; cy <= cy1; ++cy) {
        const Span ys = Cover(cy, l.chroma_v, dst.y, h);
        std::fill(row_.begin(), row_.end(), uint8_t{0});
        for (uint32_t cx = ux0; cx <= ux1; ++cx) {
            const Span xs = Cover(cx, l.chroma_h, dst.x, w);
            for (uint32_t i = 0; i < l.elements; ++i) {
                const uint8_t v = SiteValue(in, w, xs, ys, chroma_average, l.component[i]);
                row_[size_t(cx - ux0) * l.elements + i] |=
                    static_cast<uint8_t>(Narrow(v, l.bits[i]) << (l.shift[i] - 8u * i));
            }
        }
        write(dst.base[1] + cy * dst.stride[1] + ux0 * l.elements, row_.data(),
              static_cast<uint32_t>(row_.size()));
    }
}

}
