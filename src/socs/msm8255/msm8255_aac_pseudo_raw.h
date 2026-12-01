#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class Msm8255AacPseudoRaw {
public:
    enum class Result : uint32_t {
        kOk,
        kBadSync,
    };

    void   Clear();
    Result Push(const uint8_t* data, size_t bytes, std::vector<std::vector<uint8_t>>& units);
    size_t PendingBytes() const { return partial_.size(); }

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    std::vector<uint8_t> partial_;
};

}
