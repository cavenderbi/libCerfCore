#pragma once

#include <cstddef>
#include <cstdint>

namespace cerfcore {

struct AacHuffmanBook {
    const uint32_t* codes = nullptr;
    const uint8_t*  bits  = nullptr;
    size_t          size  = 0;
};

inline constexpr uint32_t kAacSpectralBooks = 11u;

AacHuffmanBook AacSpectralBook(uint32_t codebook);
AacHuffmanBook AacScalefactorBook();

}
