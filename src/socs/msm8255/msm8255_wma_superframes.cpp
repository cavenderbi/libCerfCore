#include "msm8255_wma_superframes.h"
#include "msm8255_wma_spill_header.h"

#include "../../core/msb_bit_reader.h"
#include "../../core/msb_bit_writer.h"
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <bit>

namespace cerfcore {

namespace {

constexpr uint32_t kByteBits           = 8u;
constexpr uint32_t kNibbleBits         = 4u;
constexpr Msm8255WmaSpillShape kV2Shape = {.format_mask = 0xF0u, .format_value = 0x00u, .start_zero_mask = 0x8Fu};
constexpr uint32_t kSuperframeIndex    = 0u;
constexpr uint32_t kNoSpilledBits      = 0u;
constexpr uint32_t kBytesPerWord       = 2u;
constexpr uint32_t kPacketsPerBuffer   = 2u;
constexpr uint32_t kSlackBytes         = 8u;
constexpr size_t   kMaxSuperframeBytes = 32768u;
constexpr uint32_t kCopyChunkBits      = 32u;

constexpr uint32_t kHighRateSamples  = 2048u;
constexpr uint32_t kMidRateSamples   = 1024u;
constexpr uint32_t kLowRateSamples   = 512u;
constexpr uint32_t kMidRateLimitHz   = 22050u;
constexpr uint32_t kLowRateLimitHz   = 16000u;
constexpr float    kBytesPerFrameBit = 0.125f;
constexpr float    kRoundHalf        = 0.5f;
constexpr uint32_t kFieldExtraBits   = 5u;

}

uint32_t Msm8255WmaSuperframes::OffsetFieldBits(uint32_t sample_rate, uint32_t channels, uint32_t bytes_per_second) {
    const uint32_t samples = sample_rate > kMidRateLimitHz ? kHighRateSamples
                           : sample_rate > kLowRateLimitHz ? kMidRateSamples
                                                           : kLowRateSamples;
    const float bits_per_sample = static_cast<float>(bytes_per_second) * static_cast<float>(kByteBits) /
                                  static_cast<float>(channels * sample_rate);
    const auto frame_bytes = static_cast<uint32_t>(static_cast<float>(samples) * kBytesPerFrameBit * bits_per_sample +
                                                   kRoundHalf);
    const uint32_t log2 = frame_bytes > 1u ? static_cast<uint32_t>(std::bit_width(frame_bytes)) - 1u : 0u;
    return log2 + kFieldExtraBits;
}

void Msm8255WmaSuperframes::Reset(uint32_t offset_field_bits) {
    offset_field_bits_ = offset_field_bits;
    packet_words_      = 0;
}

void Msm8255WmaSuperframes::SaveState(StateWriter& w) const {
    w.Write<uint32_t>("wma_v2_offset_field_bits", offset_field_bits_);
    w.Write<uint32_t>("wma_v2_packet_words", packet_words_);
}

void Msm8255WmaSuperframes::RestoreState(StateReader& r) {
    r.Read("wma_v2_offset_field_bits", offset_field_bits_);
    r.Read("wma_v2_packet_words", packet_words_);
}

Msm8255WmaSuperframes::Result Msm8255WmaSuperframes::Build(const uint8_t* data, size_t bytes,
                                                           std::vector<std::vector<uint8_t>>& superframes) {
    const std::vector<Msm8255WmaSpillUnit> units = SplitMsm8255WmaSpillUnits(data, bytes, kV2Shape);
    if (units.empty()) return Result::kBadHeader;
    if (packet_words_ == 0u) packet_words_ = units.front().header.packet_words;
    if (units.front().header.packet_words != packet_words_) return Result::kPacketSizeChanged;
    const size_t superframe_bytes = packet_words_ * kBytesPerWord * kPacketsPerBuffer + kSlackBytes;
    if (superframe_bytes > kMaxSuperframeBytes) return Result::kTooLarge;
    for (const Msm8255WmaSpillUnit& unit : units) {
        superframes.emplace_back();
        const Result r = BuildUnit(data + unit.offset, unit.bytes, unit.header, superframe_bytes, superframes.back());
        if (r != Result::kOk) return r;
    }
    return Result::kOk;
}

Msm8255WmaSuperframes::Result Msm8255WmaSuperframes::BuildUnit(const uint8_t* data, size_t bytes,
                                                               const Msm8255WmaSpillHeader& header,
                                                               size_t superframe_bytes,
                                                               std::vector<uint8_t>& superframe) const {
    MsbBitWriter out;
    out.Put(kSuperframeIndex, kNibbleBits);
    out.Put(header.format_byte, kNibbleBits);
    out.Put(kNoSpilledBits, offset_field_bits_);
    const size_t capacity = superframe_bytes * kByteBits - kNibbleBits * 2u - offset_field_bits_;
    MsbBitReader in(data, bytes, header.data_bit);
    size_t       copy = std::min(capacity, in.Remaining());
    while (copy > 0u) {
        const auto chunk = static_cast<uint32_t>(std::min<size_t>(copy, kCopyChunkBits));
        out.Put(in.Get(chunk), chunk);
        copy -= chunk;
    }
    while (in.Remaining() > 0u) {
        const auto chunk = static_cast<uint32_t>(std::min<size_t>(in.Remaining(), kCopyChunkBits));
        if (in.Get(chunk) != 0u) return Result::kOverflow;
    }
    superframe = out.Bytes();
    superframe.resize(superframe_bytes, 0u);
    return Result::kOk;
}

}
