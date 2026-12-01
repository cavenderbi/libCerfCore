#include "msm8255_wma_pro_repacketizer.h"
#include "msm8255_wma_spill_header.h"

#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <bit>
#include <optional>

namespace cerfcore {

namespace {

constexpr Msm8255WmaSpillShape kProShape = {.format_mask = 0xFFu, .format_value = 0x01u, .start_zero_mask = 0x83u};
constexpr uint32_t kBytesPerWord     = 2u;
constexpr uint32_t kByteBits         = 8u;
constexpr uint32_t kLenPrefixFlag    = 0x0040u;
constexpr uint32_t kFrameLenExtraBits = 4u;
constexpr uint32_t kSequenceBits     = 4u;
constexpr uint32_t kSequenceMask     = 0xFu;
constexpr uint32_t kReservedBits     = 2u;
constexpr uint32_t kCopyChunkBits    = 32u;
constexpr uint32_t kTrailerBits      = 1u;
constexpr uint32_t kMoreFramesInPacket = 1u;
constexpr uint32_t kLastFrameInPacket  = 0u;

}

bool Msm8255WmaProRepacketizer::Reset(uint32_t block_align, uint32_t decode_flags) {
    block_align_    = block_align;
    frame_len_bits_ = static_cast<uint32_t>(std::bit_width(block_align)) - 1u + kFrameLenExtraBits;
    packet_bits_    = block_align * kByteBits;
    Clear();
    return (decode_flags & kLenPrefixFlag) != 0u;
}

void Msm8255WmaProRepacketizer::Clear() {
    packet_          = MsbBitWriter{};
    used_bits_       = 0;
    sequence_        = 0;
    open_            = false;
    trailer_pending_ = false;
}

void Msm8255WmaProRepacketizer::SaveState(StateWriter& w) const {
    packet_.SaveState(w, "wma_pro_packet");
    w.Write<uint32_t>("wma_pro_block_align", block_align_);
    w.Write<uint32_t>("wma_pro_frame_len_bits", frame_len_bits_);
    w.Write<uint32_t>("wma_pro_packet_bits", packet_bits_);
    w.Write<uint32_t>("wma_pro_used_bits", used_bits_);
    w.Write<uint32_t>("wma_pro_sequence", sequence_);
    w.Write<uint32_t>("wma_pro_open", open_ ? 1u : 0u);
    w.Write<uint32_t>("wma_pro_trailer_pending", trailer_pending_ ? 1u : 0u);
}

void Msm8255WmaProRepacketizer::RestoreState(StateReader& r) {
    uint32_t open = 0, trailer = 0;
    packet_.RestoreState(r, "wma_pro_packet");
    r.Read("wma_pro_block_align", block_align_);
    r.Read("wma_pro_frame_len_bits", frame_len_bits_);
    r.Read("wma_pro_packet_bits", packet_bits_);
    r.Read("wma_pro_used_bits", used_bits_);
    r.Read("wma_pro_sequence", sequence_);
    r.Read("wma_pro_open", open);
    r.Read("wma_pro_trailer_pending", trailer);
    open_            = open != 0u;
    trailer_pending_ = trailer != 0u;
}

Msm8255WmaProRepacketizer::Result Msm8255WmaProRepacketizer::Push(const uint8_t* data, size_t bytes,
                                                                  std::vector<std::vector<uint8_t>>& packets) {
    const uint32_t words = (block_align_ + 1u) / kBytesPerWord;
    if (!Msm8255WmaSpillHeaderMatches(data, bytes, 0u, words, kProShape)) return Result::kBadHeader;
    size_t unit = 0;
    while (unit < bytes) {
        const size_t  unit_bytes = bytes - unit;
        MsbBitReader  in(data + unit, unit_bytes, ParseMsm8255WmaSpillHeader(data + unit, unit_bytes)->data_bit);
        bool          last_in_packet = false;
        while (!last_in_packet && in.Remaining() >= frame_len_bits_) {
            const uint32_t frame_bits = in.Peek(frame_len_bits_);
            if (frame_bits == 0u) break;
            if (frame_bits > in.Remaining()) return Result::kTruncatedFrame;
            const Result r = Append(in, frame_bits, packets, last_in_packet);
            if (r != Result::kOk) return r;
        }
        const size_t walked_bytes = (unit_bytes * kByteBits - in.Remaining() + kByteBits - 1u) / kByteBits;
        unit = FindMsm8255WmaSpillUnit(data, bytes, unit + walked_bytes, words, kProShape);
    }
    return Result::kOk;
}

void Msm8255WmaProRepacketizer::Finish(std::vector<std::vector<uint8_t>>& packets) {
    ResolveTrailer(false);
    if (open_) Close(packets);
}

Msm8255WmaProRepacketizer::Result Msm8255WmaProRepacketizer::Append(MsbBitReader& in, uint32_t bits,
                                                                    std::vector<std::vector<uint8_t>>& packets,
                                                                    bool& last_in_source_packet) {
    ResolveTrailer(true);
    if (!open_) Open(0u);
    const bool ends_inside = used_bits_ + bits < packet_bits_;
    uint32_t   left        = bits;
    while (left > kTrailerBits) {
        const uint32_t n = std::min(left - kTrailerBits, packet_bits_ - used_bits_);
        Copy(in, n);
        left -= n;
        if (used_bits_ == packet_bits_) {
            Close(packets);
            if (left > packet_bits_ - HeaderBits()) return Result::kLongFrame;
            Open(left);
        }
    }
    last_in_source_packet = in.Get(kTrailerBits) == kLastFrameInPacket;
    used_bits_ += kTrailerBits;
    if (ends_inside) {
        trailer_pending_ = true;
        return Result::kOk;
    }
    packet_.Put(kLastFrameInPacket, kTrailerBits);
    if (used_bits_ == packet_bits_) Close(packets);
    return Result::kOk;
}

void Msm8255WmaProRepacketizer::Copy(MsbBitReader& in, uint32_t bits) {
    used_bits_ += bits;
    while (bits > 0u) {
        const uint32_t chunk = std::min(bits, kCopyChunkBits);
        packet_.Put(in.Get(chunk), chunk);
        bits -= chunk;
    }
}

void Msm8255WmaProRepacketizer::ResolveTrailer(bool another_frame) {
    if (!trailer_pending_) return;
    packet_.Put(another_frame ? kMoreFramesInPacket : kLastFrameInPacket, kTrailerBits);
    trailer_pending_ = false;
}

uint32_t Msm8255WmaProRepacketizer::HeaderBits() const { return kSequenceBits + kReservedBits + frame_len_bits_; }

void Msm8255WmaProRepacketizer::Open(uint32_t carried_bits) {
    packet_ = MsbBitWriter{};
    packet_.Put(sequence_ & kSequenceMask, kSequenceBits);
    packet_.Put(0u, kReservedBits);
    packet_.Put(carried_bits, frame_len_bits_);
    used_bits_ = HeaderBits();
    ++sequence_;
    open_ = true;
}

void Msm8255WmaProRepacketizer::Close(std::vector<std::vector<uint8_t>>& packets) {
    std::vector<uint8_t> packet = packet_.Bytes();
    packet.resize(block_align_, 0u);
    packets.push_back(std::move(packet));
    open_ = false;
}

}
