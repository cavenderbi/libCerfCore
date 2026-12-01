#pragma once

#include "aac_band_layout.h"
#include "aac_huffman_books.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cerfcore {

enum class AacRawBlockStatus : uint32_t {
    kComplete,
    kNeedMoreData,
    kInvalid,
};

struct AacRawBlockMeasure {
    AacRawBlockStatus status = AacRawBlockStatus::kNeedMoreData;
    size_t            bytes  = 0;
    const char*       reason = nullptr;
};

class AacRawBlockReader {
public:
    struct Entry {
        uint32_t code   = 0;
        uint32_t symbol = 0;
    };

    struct Index {
        std::vector<std::vector<Entry>> by_length;
    };

    AacRawBlockReader(AacBandLayout long_bands, AacBandLayout short_bands);

    AacRawBlockMeasure Measure(const uint8_t* data, size_t bytes) const;

    const Index&  Spectral(uint32_t codebook) const { return spectral_[codebook - 1u]; }
    const Index&  Scalefactor() const { return scalefactor_; }
    AacBandLayout LongBands() const { return long_bands_; }
    AacBandLayout ShortBands() const { return short_bands_; }

private:
    static Index Build(const AacHuffmanBook& book);

    AacBandLayout                          long_bands_;
    AacBandLayout                          short_bands_;
    std::array<Index, kAacSpectralBooks>   spectral_;
    Index                                  scalefactor_;
};

}
