#pragma once

#include <cstdint>
#include <vector>

namespace cerfcore {

struct H264Picture {
    uint32_t             width  = 0;
    uint32_t             height = 0;
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
};

enum class H264MbKind : uint8_t { Skip, Dc, Pcm };

}
