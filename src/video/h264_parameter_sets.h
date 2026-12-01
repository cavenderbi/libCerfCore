#pragma once

#include "h264_syntax_reader.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class H264ParameterSets {
public:
    void                   Absorb(const uint8_t* data, size_t bytes);
    std::optional<H264Sps> Active(const uint8_t* data, size_t bytes) const;
    std::vector<uint8_t>   AnnexB() const;

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    using SpsTable = std::map<uint32_t, std::optional<H264Sps>>;
    using PpsLinks = std::map<uint32_t, uint32_t>;

    void Store(const uint8_t* data, const H264NalUnit& nal);

    std::map<uint32_t, std::vector<uint8_t>> sps_;
    std::map<uint32_t, std::vector<uint8_t>> pps_;
    SpsTable                                 parsed_sps_;
    PpsLinks                                 pps_sps_;
    std::optional<uint32_t>                  last_sps_;
    std::optional<uint32_t>                  last_pps_;
};

}
