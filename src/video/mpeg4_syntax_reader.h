#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace cerfcore {

struct Mpeg4Vol {
    bool     rectangular         = true;
    uint32_t object_type         = 0;
    uint32_t width               = 0;
    uint32_t height              = 0;
    bool     interlaced          = false;
    bool     data_partitioned    = false;
    uint32_t time_increment_bits = 1;
};

struct Mpeg4Config {
    std::optional<uint32_t> profile_and_level;
    Mpeg4Vol                vol;
    size_t                  header_bytes = 0;
};

enum class Mpeg4VopKind : uint32_t {
    kI,
    kP,
    kB,
    kS,
    kNotCoded,
};

std::optional<Mpeg4Config>  ParseMpeg4Config(const uint8_t* data, size_t bytes);
std::optional<Mpeg4VopKind> ParseMpeg4Vop(const uint8_t* data, size_t bytes, const Mpeg4Vol& vol);

}
