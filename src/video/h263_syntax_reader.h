#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace cerfcore {

enum class H263PictureType : uint32_t {
    kIntra,
    kInter,
    kImprovedPb,
    kB,
    kEi,
    kEp,
};

struct H263Picture {
    H263PictureType         type = H263PictureType::kIntra;
    std::optional<uint32_t> width;
    std::optional<uint32_t> height;
};

std::optional<H263Picture> ParseH263Picture(const uint8_t* data, size_t bytes);

}
