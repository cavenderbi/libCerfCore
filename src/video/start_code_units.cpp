#include "start_code_units.h"

namespace cerfcore {

std::vector<StartCodeUnit> SplitStartCodeUnits(const uint8_t* data, size_t bytes) {
    std::vector<StartCodeUnit> units;
    auto start_code_at = [&](size_t at) {
        return at + 3u <= bytes && data[at] == 0u && data[at + 1u] == 0u && data[at + 2u] == 1u;
    };
    size_t i = 0;
    while (i < bytes && !start_code_at(i)) ++i;
    while (i < bytes) {
        const size_t begin = i + 3u;
        size_t       end   = begin;
        while (end < bytes && !start_code_at(end)) ++end;
        size_t trimmed = end;
        while (trimmed > begin && data[trimmed - 1u] == 0u) --trimmed;
        if (trimmed > begin) units.push_back({begin, trimmed - begin});
        i = end;
    }
    return units;
}

}
