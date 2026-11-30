#pragma once

#include <cstdint>
#include <vector>

namespace cerfcore {

class MsbBitWriter {
public:
    void Put(uint32_t value, uint32_t bits);
    void PutUe(uint32_t value);
    void PutSe(int32_t value);
    void PutBytes(const uint8_t* data, uint32_t count);
    void AlignWithZeros();
    void PutTrailingBits();
    bool Aligned() const;
    const std::vector<uint8_t>& Bytes() const { return bytes_; }

private:
    std::vector<uint8_t> bytes_;
    uint32_t             used_bits_ = 0;
};

}
