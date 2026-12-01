#include "msb_bit_reader.h"

namespace cerfcore {

namespace {

constexpr uint32_t kByteBits = 8u;
constexpr uint32_t kTopBit   = 7u;

}

MsbBitReader::MsbBitReader(const uint8_t* data, size_t bytes, size_t start_bit)
    : data_(data), total_bits_(bytes * kByteBits), position_(start_bit) {}

uint32_t MsbBitReader::Peek(uint32_t bits) const {
    uint32_t value = 0;
    for (uint32_t i = 0; i < bits; ++i) {
        const size_t at = position_ + i;
        value = (value << 1) | ((data_[at / kByteBits] >> (kTopBit - at % kByteBits)) & 1u);
    }
    return value;
}

uint32_t MsbBitReader::Get(uint32_t bits) {
    const uint32_t value = Peek(bits);
    position_ += bits;
    return value;
}

}
