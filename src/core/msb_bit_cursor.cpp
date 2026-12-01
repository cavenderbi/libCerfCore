#include "msb_bit_cursor.h"

namespace cerfcore {

namespace {

constexpr uint32_t kWordBits = 32u;
constexpr uint32_t kByteBits = 8u;

}

MsbBitCursor::MsbBitCursor(const uint8_t* data, size_t bytes) : data_(data), bytes_(bytes), reader_(data, bytes) {}

uint32_t MsbBitCursor::Get(uint32_t bits) {
    if (!ok_ || reader_.Remaining() < bits) {
        ok_ = false;
        return 0u;
    }
    return reader_.Get(bits);
}

void MsbBitCursor::Skip(uint32_t bits) {
    while (bits > 0u) {
        const uint32_t step = bits < kWordBits ? bits : kWordBits;
        Get(step);
        bits -= step;
    }
}

size_t MsbBitCursor::Position() const { return bytes_ * kByteBits - reader_.Remaining(); }

void MsbBitCursor::Seek(size_t bit) { reader_ = MsbBitReader(data_, bytes_, bit); }

}
