#include "msm8255_aac_raw_blocks.h"

#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr size_t kMaxBlockBytesPerChannel = 6144u / 8u;

}

bool Msm8255AacRawBlocks::Reset(uint32_t sampling_index, uint32_t channels) {
    partial_.clear();
    if (channels == 0u) {
        reader_.reset();
        return false;
    }
    sampling_index_ = sampling_index;
    channels_       = channels;
    reader_.emplace(AacLongWindowBands(sampling_index), AacShortWindowBands(sampling_index));
    return true;
}

void Msm8255AacRawBlocks::Push(const uint8_t* data, size_t bytes, std::vector<std::vector<uint8_t>>& blocks) {
    partial_.insert(partial_.end(), data, data + bytes);
    size_t at = 0;
    while (at < partial_.size()) {
        const AacRawBlockMeasure m = reader_->Measure(partial_.data() + at, partial_.size() - at);
        if (m.status == AacRawBlockStatus::kInvalid) {
            LOG(SocIis, "msm8255 aac raw: drops %zu bytes at an invalid block: %s\n", partial_.size() - at, m.reason);
            at = partial_.size();
            break;
        }
        if (m.status == AacRawBlockStatus::kNeedMoreData) {
            if (partial_.size() - at > kMaxBlockBytesPerChannel * channels_) {
                LOG(SocIis, "msm8255 aac raw: drops %zu bytes with no block end within %zu bytes\n",
                    partial_.size() - at, kMaxBlockBytesPerChannel * channels_);
                at = partial_.size();
            }
            break;
        }
        const auto first = partial_.begin() + static_cast<std::ptrdiff_t>(at);
        blocks.emplace_back(first, first + static_cast<std::ptrdiff_t>(m.bytes));
        at += m.bytes;
    }
    partial_.erase(partial_.begin(), partial_.begin() + static_cast<std::ptrdiff_t>(at));
}

void Msm8255AacRawBlocks::SaveState(StateWriter& w) const {
    w.Write("aac_raw_sampling_index", sampling_index_);
    w.Write("aac_raw_channels", channels_);
    w.Write<uint8_t>("aac_raw_configured", reader_ ? 1u : 0u);
    w.Write<uint64_t>("aac_raw_bytes", partial_.size());
    w.WriteBytes("aac_raw_partial", partial_.data(), partial_.size());
}

void Msm8255AacRawBlocks::RestoreState(StateReader& r) {
    uint32_t sampling_index = 0u, channels = 0u;
    uint8_t  configured     = 0u;
    uint64_t bytes          = 0u;
    r.Read("aac_raw_sampling_index", sampling_index);
    r.Read("aac_raw_channels", channels);
    r.Read("aac_raw_configured", configured);
    if (configured != 0u) {
        Reset(sampling_index, channels);
    } else {
        reader_.reset();
    }
    r.Read("aac_raw_bytes", bytes);
    partial_.resize(static_cast<size_t>(bytes));
    r.ReadBytes("aac_raw_partial", partial_.data(), partial_.size());
}

}
