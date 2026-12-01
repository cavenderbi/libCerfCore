#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cerfcore {

struct Msm8255WmaSpillHeader {
    uint32_t packet_words = 0;
    uint8_t  format_byte  = 0;
    uint32_t data_bit     = 0;
};

struct Msm8255WmaSpillShape {
    uint8_t format_mask     = 0;
    uint8_t format_value    = 0;
    uint8_t start_zero_mask = 0;
};

struct Msm8255WmaSpillUnit {
    Msm8255WmaSpillHeader header{};
    size_t                offset = 0;
    size_t                bytes  = 0;
};

std::optional<Msm8255WmaSpillHeader> ParseMsm8255WmaSpillHeader(const uint8_t* data, size_t bytes);
bool   Msm8255WmaSpillHeaderMatches(const uint8_t* data, size_t bytes, size_t at, uint32_t packet_words,
                                    const Msm8255WmaSpillShape& shape);
size_t FindMsm8255WmaSpillUnit(const uint8_t* data, size_t bytes, size_t from, uint32_t packet_words,
                               const Msm8255WmaSpillShape& shape);
std::vector<Msm8255WmaSpillUnit> SplitMsm8255WmaSpillUnits(const uint8_t* data, size_t bytes,
                                                           const Msm8255WmaSpillShape& shape);

}
