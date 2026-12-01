#include "msm8255_wma_spill_header.h"

#include <cerfcore/core/byte_order.h>

namespace cerfcore {

namespace {

constexpr size_t   kHeaderBytes    = 6u;
constexpr size_t   kOffPacketWords = 2u;
constexpr size_t   kOffFormatByte  = 4u;
constexpr size_t   kOffStartByte   = 5u;
constexpr uint16_t kSync           = 0xFFF0u;
constexpr uint32_t kStartBitShift  = 4u;
constexpr uint32_t kStartBitMask   = 0x07u;
constexpr uint32_t kByteBits       = 8u;

}

bool Msm8255WmaSpillHeaderMatches(const uint8_t* data, size_t bytes, size_t at, uint32_t packet_words,
                                  const Msm8255WmaSpillShape& shape) {
    if (at > bytes || bytes - at < kHeaderBytes) return false;
    const uint8_t* header = data + at;
    return cerf::be::U16(header) == kSync && cerf::be::U16(header, kOffPacketWords) == packet_words &&
           (header[kOffFormatByte] & shape.format_mask) == shape.format_value &&
           (header[kOffStartByte] & shape.start_zero_mask) == 0u;
}

size_t FindMsm8255WmaSpillUnit(const uint8_t* data, size_t bytes, size_t from, uint32_t packet_words,
                               const Msm8255WmaSpillShape& shape) {
    for (size_t at = from; at < bytes; ++at) {
        if (Msm8255WmaSpillHeaderMatches(data, bytes, at, packet_words, shape)) return at;
    }
    return bytes;
}

std::optional<Msm8255WmaSpillHeader> ParseMsm8255WmaSpillHeader(const uint8_t* data, size_t bytes) {
    if (bytes < kHeaderBytes || cerf::be::U16(data) != kSync) return std::nullopt;
    Msm8255WmaSpillHeader h;
    h.packet_words = cerf::be::U16(data, kOffPacketWords);
    h.format_byte  = data[kOffFormatByte];
    h.data_bit     = kHeaderBytes * kByteBits + ((data[kOffStartByte] >> kStartBitShift) & kStartBitMask);
    return h;
}

std::vector<Msm8255WmaSpillUnit> SplitMsm8255WmaSpillUnits(const uint8_t* data, size_t bytes,
                                                           const Msm8255WmaSpillShape& shape) {
    std::vector<Msm8255WmaSpillUnit>           units;
    const std::optional<Msm8255WmaSpillHeader> first = ParseMsm8255WmaSpillHeader(data, bytes);
    if (!first || !Msm8255WmaSpillHeaderMatches(data, bytes, 0u, first->packet_words, shape)) return units;
    size_t start = 0;
    while (start < bytes) {
        const size_t next = FindMsm8255WmaSpillUnit(data, bytes, start + kHeaderBytes, first->packet_words, shape);
        units.push_back({*ParseMsm8255WmaSpillHeader(data + start, bytes - start), start, next - start});
        start = next;
    }
    return units;
}

}
