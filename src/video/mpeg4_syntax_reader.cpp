#include "mpeg4_syntax_reader.h"
#include "start_code_units.h"

#include "../core/msb_bit_cursor.h"

namespace cerfcore {

namespace {

constexpr uint32_t kCodeVos           = 0xB0u;
constexpr uint32_t kCodeVop           = 0xB6u;
constexpr uint32_t kCodeVolFirst      = 0x20u;
constexpr uint32_t kCodeVolLast       = 0x2Fu;
constexpr uint32_t kAspectExtended    = 15u;
constexpr uint32_t kShapeRectangular  = 0u;
constexpr uint32_t kSpriteStatic      = 1u;
constexpr uint32_t kSpriteGmc         = 2u;
constexpr uint32_t kVbvParameterBits  = 79u;
constexpr uint32_t kStaticSpriteBits  = 56u;
constexpr uint32_t kMatrixEntries     = 64u;
constexpr uint32_t kComplexityMethods = 2u;
constexpr uint32_t kComplexityMethodV2 = 1u;

uint32_t TimeIncrementBits(uint32_t resolution) {
    uint32_t bits = 0;
    for (uint32_t v = resolution - 1u; v != 0u; v >>= 1) ++bits;
    return bits == 0u ? 1u : bits;
}

bool SkipComplexityEstimation(MsbBitCursor& b) {
    const uint32_t method = b.Get(2);
    if (method >= kComplexityMethods) return true;
    if (b.Get(1) == 0u) b.Skip(6);
    if (b.Get(1) == 0u) b.Skip(4);
    if (b.Get(1) == 0u) return false;
    if (b.Get(1) == 0u) b.Skip(4);
    if (b.Get(1) == 0u) b.Skip(6);
    if (b.Get(1) == 0u) return false;
    if (method == kComplexityMethodV2) b.Skip(2);
    return true;
}

void SkipQuantMatrices(MsbBitCursor& b) {
    for (int matrix = 0; matrix < 2; ++matrix) {
        if (b.Get(1) == 0u) continue;
        for (uint32_t i = 0; i < kMatrixEntries && b.Ok(); ++i) {
            if (b.Get(8) == 0u) break;
        }
    }
}

std::optional<Mpeg4Vol> ParseVol(const uint8_t* data, size_t bytes) {
    MsbBitCursor b(data, bytes);
    Mpeg4Vol vol;
    b.Get(1);
    vol.object_type = b.Get(8);
    uint32_t verid  = 1u;
    if (b.Get(1) != 0u) {
        verid = b.Get(4);
        b.Get(3);
    }
    if (b.Get(4) == kAspectExtended) b.Get(16);
    if (b.Get(1) != 0u) {
        b.Get(3);
        if (b.Get(1) != 0u) b.Skip(kVbvParameterBits);
    }
    if (b.Get(2) != kShapeRectangular) {
        vol.rectangular = false;
        return b.Ok() ? std::optional<Mpeg4Vol>(vol) : std::nullopt;
    }
    b.Get(1);
    const uint32_t resolution = b.Get(16);
    if (resolution == 0u) return std::nullopt;
    vol.time_increment_bits = TimeIncrementBits(resolution);
    b.Get(1);
    if (b.Get(1) != 0u) b.Skip(vol.time_increment_bits);
    b.Get(1);
    vol.width = b.Get(13);
    b.Get(1);
    vol.height = b.Get(13);
    b.Get(1);
    vol.interlaced = b.Get(1) != 0u;
    b.Get(1);
    const uint32_t sprite = b.Get(verid == 1u ? 1u : 2u);
    if (sprite == kSpriteStatic || sprite == kSpriteGmc) {
        if (sprite == kSpriteStatic) b.Skip(kStaticSpriteBits);
        b.Skip(9);
        if (sprite == kSpriteStatic) b.Get(1);
    }
    if (b.Get(1) != 0u) b.Get(8);
    if (b.Get(1) != 0u) SkipQuantMatrices(b);
    if (verid != 1u) b.Get(1);
    if (b.Get(1) == 0u) {
        const size_t position = b.Position();
        if (!SkipComplexityEstimation(b)) b.Seek(position);
    }
    b.Get(1);
    vol.data_partitioned = b.Get(1) != 0u;
    if (!b.Ok() || vol.width == 0u || vol.height == 0u) return std::nullopt;
    return vol;
}

}

std::optional<Mpeg4Config> ParseMpeg4Config(const uint8_t* data, size_t bytes) {
    Mpeg4Config config;
    config.header_bytes = bytes;
    bool have_vol       = false;
    for (const StartCodeUnit& u : SplitStartCodeUnits(data, bytes)) {
        const uint32_t code = data[u.offset];
        if (code == kCodeVop) {
            size_t end = u.offset - 3u;
            while (end > 0u && data[end - 1u] == 0u) --end;
            config.header_bytes = end;
            break;
        }
        if (code == kCodeVos && u.bytes >= 2u) config.profile_and_level = data[u.offset + 1u];
        if (code >= kCodeVolFirst && code <= kCodeVolLast && !have_vol) {
            const auto vol = ParseVol(data + u.offset + 1u, u.bytes - 1u);
            if (!vol) return std::nullopt;
            config.vol = *vol;
            have_vol   = true;
        }
    }
    if (!have_vol) return std::nullopt;
    return config;
}

std::optional<Mpeg4VopKind> ParseMpeg4Vop(const uint8_t* data, size_t bytes, const Mpeg4Vol& vol) {
    for (const StartCodeUnit& u : SplitStartCodeUnits(data, bytes)) {
        if (data[u.offset] != kCodeVop) continue;
        MsbBitCursor b(data + u.offset + 1u, u.bytes - 1u);
        const uint32_t type = b.Get(2);
        uint32_t       base = b.Get(1);
        while (base != 0u) base = b.Get(1);
        b.Get(1);
        b.Skip(vol.time_increment_bits);
        b.Get(1);
        const bool coded = b.Get(1) != 0u;
        if (!b.Ok()) return std::nullopt;
        if (!coded) return Mpeg4VopKind::kNotCoded;
        return static_cast<Mpeg4VopKind>(type);
    }
    return std::nullopt;
}

}
