#include "msb_bit_writer.h"

#include <cerfcore/state/state_stream.h>

#include <string>

namespace cerfcore {

namespace {

constexpr uint32_t kByteBits = 8u;

}

void MsbBitWriter::Put(uint32_t value, uint32_t bits) {
    for (uint32_t i = bits; i > 0u; --i) {
        if (used_bits_ % kByteBits == 0u) bytes_.push_back(0u);
        const uint32_t bit = (value >> (i - 1u)) & 1u;
        bytes_.back() |= static_cast<uint8_t>(bit << (kByteBits - 1u - used_bits_ % kByteBits));
        ++used_bits_;
    }
}

void MsbBitWriter::PutUe(uint32_t value) {
    const uint64_t code = static_cast<uint64_t>(value) + 1u;
    uint32_t       bits = 0u;
    while ((code >> (bits + 1u)) != 0u) ++bits;
    Put(0u, bits);
    Put(static_cast<uint32_t>(code >> 32), bits >= 32u ? 1u : 0u);
    Put(static_cast<uint32_t>(code), bits >= 32u ? 32u : bits + 1u);
}

void MsbBitWriter::PutSe(int32_t value) {
    const int64_t v = value;
    PutUe(static_cast<uint32_t>(v > 0 ? 2 * v - 1 : -2 * v));
}

void MsbBitWriter::PutBytes(const uint8_t* data, uint32_t count) {
    if (Aligned()) {
        bytes_.insert(bytes_.end(), data, data + count);
        used_bits_ += count * kByteBits;
        return;
    }
    for (uint32_t i = 0; i < count; ++i) Put(data[i], kByteBits);
}

void MsbBitWriter::AlignWithZeros() {
    used_bits_ = static_cast<uint32_t>(bytes_.size()) * kByteBits;
}

void MsbBitWriter::PutTrailingBits() {
    Put(1u, 1u);
    AlignWithZeros();
}

bool MsbBitWriter::Aligned() const { return used_bits_ % kByteBits == 0u; }

void MsbBitWriter::SaveState(StateWriter& w, const char* name) const {
    const std::string prefix(name);
    w.Write<uint64_t>((prefix + "_bytes").c_str(), bytes_.size());
    w.WriteBytes((prefix + "_data").c_str(), bytes_.data(), bytes_.size());
    w.Write<uint32_t>((prefix + "_used_bits").c_str(), used_bits_);
}

void MsbBitWriter::RestoreState(StateReader& r, const char* name) {
    const std::string prefix(name);
    uint64_t          bytes = 0;
    r.Read((prefix + "_bytes").c_str(), bytes);
    bytes_.resize(static_cast<size_t>(bytes));
    r.ReadBytes((prefix + "_data").c_str(), bytes_.data(), bytes_.size());
    r.Read((prefix + "_used_bits").c_str(), used_bits_);
}

}
