#pragma once

#include <cstddef>
#include <cstdint>

namespace cerfcore {

class MsbBitReader {
public:
    MsbBitReader(const uint8_t* data, size_t bytes, size_t start_bit = 0);

    uint32_t Peek(uint32_t bits) const;
    uint32_t Get(uint32_t bits);
    size_t   Remaining() const { return total_bits_ - position_; }

private:
    const uint8_t* data_       = nullptr;
    size_t         total_bits_ = 0;
    size_t         position_   = 0;
};

}
