#pragma once

#include "msm8255_wma_spill_header.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class Msm8255WmaSuperframes {
public:
    enum class Result : uint32_t {
        kOk,
        kBadHeader,
        kPacketSizeChanged,
        kTooLarge,
        kOverflow,
    };

    static uint32_t OffsetFieldBits(uint32_t sample_rate, uint32_t channels, uint32_t bytes_per_second);

    void   Reset(uint32_t offset_field_bits);
    Result Build(const uint8_t* data, size_t bytes, std::vector<std::vector<uint8_t>>& superframes);

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    Result BuildUnit(const uint8_t* data, size_t bytes, const Msm8255WmaSpillHeader& header, size_t superframe_bytes,
                     std::vector<uint8_t>& superframe) const;

    uint32_t offset_field_bits_ = 0;
    uint32_t packet_words_      = 0;
};

}
