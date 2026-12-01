#pragma once

#include "../../audio/aac_raw_block_reader.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class Msm8255AacRawBlocks {
public:
    bool Reset(uint32_t sampling_index, uint32_t channels);
    void Clear() { partial_.clear(); }
    void Push(const uint8_t* data, size_t bytes, std::vector<std::vector<uint8_t>>& blocks);

    size_t PendingBytes() const { return partial_.size(); }

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    std::optional<AacRawBlockReader> reader_;
    std::vector<uint8_t>             partial_;
    uint32_t                         sampling_index_ = 0u;
    uint32_t                         channels_       = 0u;
};

}
