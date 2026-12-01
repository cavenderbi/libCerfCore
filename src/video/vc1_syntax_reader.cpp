#include "vc1_syntax_reader.h"
#include "start_code_units.h"

#include "../core/msb_bit_cursor.h"

namespace cerfcore {

namespace {

constexpr uint32_t kCodeFrame         = 0x0Du;
constexpr uint32_t kCodeSequence      = 0x0Fu;
constexpr uint32_t kChroma420         = 1u;
constexpr uint32_t kCodedSizeUnit     = 2u;
constexpr uint32_t kStructCMiddleBits = 20u;
constexpr uint32_t kMaxUnaryPtype     = 4u;
constexpr uint32_t kFieldCoding       = 2u;
constexpr uint32_t kFieldTypeB        = 4u;
constexpr uint32_t kFieldTypeSecond   = 2u;
constexpr uint32_t kCodeEntryPoint    = 0x0Eu;
constexpr uint32_t kHrdBucketBits     = 32u;
constexpr uint32_t kHrdFullnessBits   = 8u;
constexpr uint32_t kEntryPointFixedBits = 13u;
constexpr uint32_t kAspectExplicit    = 15u;

void SkipDisplayInfo(MsbBitCursor& b) {
    b.Skip(28);
    if (b.Get(1) != 0u && b.Get(4) == kAspectExplicit) b.Skip(16);
    if (b.Get(1) != 0u) b.Skip(b.Get(1) != 0u ? 16u : 12u);
    if (b.Get(1) != 0u) b.Skip(24);
}

uint32_t FrameCodingMode(MsbBitCursor& b) {
    if (b.Get(1) == 0u) return 0u;
    return b.Get(1) == 0u ? 1u : kFieldCoding;
}

std::optional<Vc1PictureType> AdvancedPicture(MsbBitCursor& b, const Vc1SequenceHeader& header) {
    if (header.interlace && FrameCodingMode(b) == kFieldCoding) {
        const uint32_t type = b.Get(3);
        if (!b.Ok()) return std::nullopt;
        if ((type & kFieldTypeB) != 0u) {
            return (type & kFieldTypeSecond) != 0u ? Vc1PictureType::kBi : Vc1PictureType::kB;
        }
        return (type & kFieldTypeSecond) != 0u ? Vc1PictureType::kP : Vc1PictureType::kI;
    }
    uint32_t ones = 0;
    while (ones < kMaxUnaryPtype && b.Get(1) != 0u) ++ones;
    if (!b.Ok()) return std::nullopt;
    switch (ones) {
        case 0: return Vc1PictureType::kP;
        case 1: return Vc1PictureType::kB;
        case 2: return Vc1PictureType::kI;
        case 3: return Vc1PictureType::kBi;
        default: return Vc1PictureType::kSkipped;
    }
}

std::optional<Vc1PictureType> SimplePicture(MsbBitCursor& b, const Vc1SequenceHeader& header) {
    if (header.finterpflag) b.Get(1);
    b.Get(2);
    if (header.rangered) b.Get(1);
    Vc1PictureType type = Vc1PictureType::kI;
    if (b.Get(1) != 0u) {
        type = Vc1PictureType::kP;
    } else if (header.max_b_frames != 0u && b.Get(1) == 0u) {
        type = Vc1PictureType::kB;
    }
    if (!b.Ok()) return std::nullopt;
    return type;
}

}

std::optional<Vc1SequenceHeader> ParseVc1StructC(const uint8_t* data, size_t bytes) {
    MsbBitCursor      b(data, bytes);
    Vc1SequenceHeader h;
    h.profile = b.Get(2);
    if (h.profile == kVc1ProfileAdvanced) return std::nullopt;
    if (b.Get(1) != 0u || b.Get(1) != 0u) return std::nullopt;
    b.Skip(kStructCMiddleBits);
    h.rangered     = b.Get(1) != 0u;
    h.max_b_frames = b.Get(3);
    b.Get(2);
    h.finterpflag  = b.Get(1) != 0u;
    h.header_bytes = bytes;
    if (!b.Ok()) return std::nullopt;
    return h;
}

std::optional<Vc1SequenceHeader> ParseVc1AdvancedHeader(const uint8_t* data, size_t bytes) {
    std::optional<Vc1SequenceHeader> header;
    size_t                           header_bytes = bytes;
    for (const StartCodeUnit& u : SplitStartCodeUnits(data, bytes)) {
        const uint32_t code = data[u.offset];
        if (code == kCodeFrame) {
            header_bytes = u.offset - 3u;
            while (header_bytes > 0u && data[header_bytes - 1u] == 0u) --header_bytes;
            break;
        }
        if (code != kCodeSequence || header) continue;
        MsbBitCursor      b(data + u.offset + 1u, u.bytes - 1u);
        Vc1SequenceHeader h;
        h.profile = b.Get(2);
        h.level   = b.Get(3);
        if (h.profile != kVc1ProfileAdvanced || b.Get(2) != kChroma420) return std::nullopt;
        b.Skip(9);
        h.max_coded_width  = (b.Get(12) + 1u) * kCodedSizeUnit;
        h.max_coded_height = (b.Get(12) + 1u) * kCodedSizeUnit;
        b.Get(1);
        h.interlace   = b.Get(1) != 0u;
        b.Get(1);
        h.finterpflag = b.Get(1) != 0u;
        b.Get(1);
        if (b.Get(1) != 0u) return std::nullopt;
        if (b.Get(1) != 0u) SkipDisplayInfo(b);
        if (b.Get(1) != 0u) {
            h.hrd_buckets = b.Get(5);
            b.Skip(8);
            b.Skip(h.hrd_buckets * kHrdBucketBits);
        }
        if (!b.Ok()) return std::nullopt;
        h.coded_width     = h.max_coded_width;
        h.coded_height    = h.max_coded_height;
        h.sequence_offset = u.offset - 3u;
        h.sequence_bytes  = u.bytes + 3u;
        header            = h;
    }
    if (!header) return std::nullopt;
    if (const auto size = ParseVc1EntryPointSize(data, header_bytes, *header)) {
        header->coded_width  = size->width;
        header->coded_height = size->height;
    }
    header->header_bytes = header_bytes;
    return header;
}

std::optional<Vc1CodedSize> ParseVc1EntryPointSize(const uint8_t* data, size_t bytes, const Vc1SequenceHeader& header) {
    for (const StartCodeUnit& u : SplitStartCodeUnits(data, bytes)) {
        if (data[u.offset] != kCodeEntryPoint) continue;
        MsbBitCursor b(data + u.offset + 1u, u.bytes - 1u);
        b.Skip(kEntryPointFixedBits);
        b.Skip(header.hrd_buckets * kHrdFullnessBits);
        Vc1CodedSize size{header.max_coded_width, header.max_coded_height};
        if (b.Get(1) != 0u) {
            size.width  = (b.Get(12) + 1u) * kCodedSizeUnit;
            size.height = (b.Get(12) + 1u) * kCodedSizeUnit;
        }
        if (!b.Ok()) return std::nullopt;
        return size;
    }
    return std::nullopt;
}

std::optional<Vc1PictureType> ParseVc1Picture(const uint8_t* data, size_t bytes, const Vc1SequenceHeader& header) {
    if (header.profile != kVc1ProfileAdvanced) {
        MsbBitCursor b(data, bytes);
        return SimplePicture(b, header);
    }
    const auto units = SplitStartCodeUnits(data, bytes);
    if (units.empty()) {
        MsbBitCursor b(data, bytes);
        return AdvancedPicture(b, header);
    }
    for (const StartCodeUnit& u : units) {
        if (data[u.offset] != kCodeFrame) continue;
        MsbBitCursor b(data + u.offset + 1u, u.bytes - 1u);
        return AdvancedPicture(b, header);
    }
    return std::nullopt;
}

}
