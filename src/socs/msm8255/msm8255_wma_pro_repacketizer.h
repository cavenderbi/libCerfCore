#pragma once

#include "../../core/msb_bit_reader.h"
#include "../../core/msb_bit_writer.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cerfcore {

class Msm8255WmaProRepacketizer {
public:
    enum class Result : uint32_t {
        kOk,
        kBadHeader,
        kTruncatedFrame,
        kLongFrame,
    };

    bool   Reset(uint32_t block_align, uint32_t decode_flags);
    void   Clear();
    Result Push(const uint8_t* data, size_t bytes, std::vector<std::vector<uint8_t>>& packets);
    void   Finish(std::vector<std::vector<uint8_t>>& packets);

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    Result Append(MsbBitReader& in, uint32_t bits, std::vector<std::vector<uint8_t>>& packets,
                  bool& last_in_source_packet);
    void   Copy(MsbBitReader& in, uint32_t bits);
    void   ResolveTrailer(bool another_frame);
    void   Open(uint32_t carried_bits);
    void   Close(std::vector<std::vector<uint8_t>>& packets);
    uint32_t HeaderBits() const;

    MsbBitWriter packet_;
    uint32_t     block_align_     = 0;
    uint32_t     frame_len_bits_  = 0;
    uint32_t     packet_bits_     = 0;
    uint32_t     used_bits_       = 0;
    uint32_t     sequence_        = 0;
    bool         open_            = false;
    bool         trailer_pending_ = false;
};

}
