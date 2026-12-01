#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace cerfcore {

struct Vc1SequenceHeader {
    uint32_t profile          = 0;
    uint32_t level            = 0;
    uint32_t max_coded_width  = 0;
    uint32_t max_coded_height = 0;
    uint32_t coded_width      = 0;
    uint32_t coded_height     = 0;
    uint32_t hrd_buckets      = 0;
    bool     interlace        = false;
    bool     finterpflag      = false;
    bool     rangered         = false;
    uint32_t max_b_frames     = 0;
    size_t   header_bytes     = 0;
    size_t   sequence_offset  = 0;
    size_t   sequence_bytes   = 0;
};

enum class Vc1PictureType : uint32_t {
    kI,
    kP,
    kB,
    kBi,
    kSkipped,
};

struct Vc1CodedSize {
    uint32_t width  = 0;
    uint32_t height = 0;
};

inline constexpr uint32_t kVc1ProfileComplex  = 2u;
inline constexpr uint32_t kVc1ProfileAdvanced = 3u;

std::optional<Vc1SequenceHeader> ParseVc1StructC(const uint8_t* data, size_t bytes);
std::optional<Vc1SequenceHeader> ParseVc1AdvancedHeader(const uint8_t* data, size_t bytes);
std::optional<Vc1CodedSize> ParseVc1EntryPointSize(const uint8_t* data, size_t bytes, const Vc1SequenceHeader& header);
std::optional<Vc1PictureType>    ParseVc1Picture(const uint8_t* data, size_t bytes, const Vc1SequenceHeader& header);

}
