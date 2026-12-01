#include "h263_syntax_reader.h"

#include "../core/msb_bit_cursor.h"

#include <array>

namespace cerfcore {

namespace {

constexpr uint32_t kPictureStartCode   = 0x20u;
constexpr uint32_t kPictureStartBits   = 22u;
constexpr uint32_t kSourceFormatPlus   = 7u;
constexpr uint32_t kSourceFormatCustom = 6u;
constexpr uint32_t kUfepFull           = 1u;
constexpr uint32_t kOpptypeTailBits    = 15u;
constexpr uint32_t kMpptypeTailBits    = 6u;
constexpr uint32_t kLastPictureType    = 5u;
constexpr uint32_t kCustomWidthUnit    = 4u;
constexpr uint32_t kCustomHeightUnit   = 4u;

struct SourceSize {
    uint32_t width  = 0;
    uint32_t height = 0;
};

constexpr std::array<SourceSize, 6> kStandardSizes{{
    {0u, 0u},
    {128u, 96u},
    {176u, 144u},
    {352u, 288u},
    {704u, 576u},
    {1408u, 1152u},
}};

bool IsStandardFormat(uint32_t format) { return format >= 1u && format < kStandardSizes.size(); }

}

std::optional<H263Picture> ParseH263Picture(const uint8_t* data, size_t bytes) {
    MsbBitCursor b(data, bytes);
    if (b.Get(kPictureStartBits) != kPictureStartCode) return std::nullopt;
    b.Get(8);
    if (b.Get(2) != 2u) return std::nullopt;
    b.Get(3);
    const uint32_t format = b.Get(3);
    H263Picture    picture;
    if (format != kSourceFormatPlus) {
        if (!IsStandardFormat(format)) return std::nullopt;
        picture.type   = b.Get(1) != 0u ? H263PictureType::kInter : H263PictureType::kIntra;
        picture.width  = kStandardSizes[format].width;
        picture.height = kStandardSizes[format].height;
        return b.Ok() ? std::optional<H263Picture>(picture) : std::nullopt;
    }
    const uint32_t ufep       = b.Get(3);
    uint32_t       ext_format = 0;
    if (ufep == kUfepFull) {
        ext_format = b.Get(3);
        b.Get(kOpptypeTailBits);
    } else if (ufep != 0u) {
        return std::nullopt;
    }
    const uint32_t type = b.Get(3);
    b.Get(kMpptypeTailBits);
    if (type > kLastPictureType) return std::nullopt;
    picture.type = static_cast<H263PictureType>(type);
    if (ufep == kUfepFull) {
        if (b.Get(1) != 0u) b.Get(2);
        if (ext_format == kSourceFormatCustom) {
            b.Get(4);
            const uint32_t pwi = b.Get(9);
            b.Get(1);
            const uint32_t phi = b.Get(9);
            picture.width      = (pwi + 1u) * kCustomWidthUnit;
            picture.height     = phi * kCustomHeightUnit;
        } else if (IsStandardFormat(ext_format)) {
            picture.width  = kStandardSizes[ext_format].width;
            picture.height = kStandardSizes[ext_format].height;
        } else {
            return std::nullopt;
        }
    }
    return b.Ok() ? std::optional<H263Picture>(picture) : std::nullopt;
}

}
