#include "msm8255_aac_pseudo_raw.h"

#include <cerfcore/core/byte_order.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr size_t   kHeaderBytes   = 4u;
constexpr size_t   kLengthAt      = 2u;
constexpr uint16_t kSync          = 0xFFFFu;

}

void Msm8255AacPseudoRaw::Clear() { partial_.clear(); }

Msm8255AacPseudoRaw::Result Msm8255AacPseudoRaw::Push(const uint8_t* data, size_t bytes,
                                                      std::vector<std::vector<uint8_t>>& units) {
    partial_.insert(partial_.end(), data, data + bytes);
    size_t at = 0;
    while (partial_.size() - at >= kHeaderBytes) {
        if (cerf::be::U16(partial_.data(), at) != kSync) return Result::kBadSync;
        const size_t length = cerf::be::U16(partial_.data(), at + kLengthAt);
        const size_t span   = (kHeaderBytes + length + 1u) & ~size_t{1};
        if (partial_.size() - at < span) break;
        const auto first = partial_.begin() + static_cast<std::ptrdiff_t>(at + kHeaderBytes);
        units.emplace_back(first, first + static_cast<std::ptrdiff_t>(length));
        at += span;
    }
    partial_.erase(partial_.begin(), partial_.begin() + static_cast<std::ptrdiff_t>(at));
    return Result::kOk;
}

void Msm8255AacPseudoRaw::SaveState(StateWriter& w) const {
    w.Write<uint64_t>("aac_pseudo_raw_bytes", partial_.size());
    w.WriteBytes("aac_pseudo_raw_partial", partial_.data(), partial_.size());
}

void Msm8255AacPseudoRaw::RestoreState(StateReader& r) {
    uint64_t bytes = 0u;
    r.Read("aac_pseudo_raw_bytes", bytes);
    partial_.resize(static_cast<size_t>(bytes));
    r.ReadBytes("aac_pseudo_raw_partial", partial_.data(), partial_.size());
}

}
