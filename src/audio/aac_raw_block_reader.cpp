#include "aac_raw_block_reader.h"

#include "../core/msb_bit_cursor.h"

#include <algorithm>
#include <initializer_list>

namespace cerfcore {

namespace {

constexpr uint32_t kElementBits = 3u;
constexpr uint32_t kTagBits     = 4u;
constexpr uint32_t kSce         = 0u;
constexpr uint32_t kCpe         = 1u;
constexpr uint32_t kCce         = 2u;
constexpr uint32_t kLfe         = 3u;
constexpr uint32_t kDse         = 4u;
constexpr uint32_t kPce         = 5u;
constexpr uint32_t kFil         = 6u;
constexpr uint32_t kEnd         = 7u;

constexpr uint32_t kEightShortSequence = 2u;
constexpr uint32_t kShortWindows       = 8u;
constexpr uint32_t kGroupingBits       = 7u;
constexpr uint32_t kMaxGroupedBands    = kShortWindows * 64u;

constexpr uint32_t kZeroBook      = 0u;
constexpr uint32_t kFirstPairBook = 5u;
constexpr uint32_t kEscapeBook    = 11u;
constexpr uint32_t kReservedBook  = 12u;
constexpr uint32_t kNoiseBook     = 13u;
constexpr uint32_t kNoisePcmBits  = 9u;

constexpr uint32_t kEscapeValue     = 16u;
constexpr uint32_t kMaxEscapePrefix = 8u;
constexpr uint32_t kEscapeWordBase  = 4u;

constexpr uint32_t kLongTnsMaxOrder  = 12u;
constexpr uint32_t kShortTnsMaxOrder = 7u;

constexpr uint32_t kMsMaskPerBand  = 1u;
constexpr uint32_t kMsMaskReserved = 3u;
constexpr uint32_t kAfterImdct     = 3u;
constexpr uint32_t kCpeBothGains   = 3u;
constexpr uint32_t kFillEscape     = 15u;
constexpr uint32_t kDseEscape      = 255u;
constexpr uint32_t kByteBits       = 8u;

constexpr std::array<uint32_t, 12> kModulo   = {0u, 3u, 3u, 3u, 3u, 9u, 9u, 8u, 8u, 13u, 13u, 17u};
constexpr std::array<bool, 12>     kUnsigned = {false, false, false, true, true, false,
                                                false, true,  true,  true, true, true};

struct IcsInfo {
    bool                                short_windows = false;
    uint32_t                            max_sfb       = 0u;
    uint32_t                            groups        = 1u;
    std::array<uint32_t, kShortWindows> group_len{1u};
    AacBandLayout                       bands;
};

using BandBooks = std::array<uint8_t, kMaxGroupedBands>;

class BlockParser {
public:
    BlockParser(const AacRawBlockReader& reader, const uint8_t* data, size_t bytes)
        : reader_(reader), cursor_(data, bytes) {}

    AacRawBlockMeasure Run() {
        if (Elements()) return AacRawBlockMeasure{AacRawBlockStatus::kComplete, cursor_.Position() / kByteBits};
        if (reason_ != nullptr) return AacRawBlockMeasure{AacRawBlockStatus::kInvalid, 0u, reason_};
        return AacRawBlockMeasure{};
    }

private:
    bool Read(uint32_t bits, uint32_t& value) {
        value = cursor_.Get(bits);
        return cursor_.Ok();
    }

    bool SkipBits(size_t bits) {
        cursor_.Skip(static_cast<uint32_t>(bits));
        return cursor_.Ok();
    }

    bool Fail(const char* reason) {
        reason_ = reason;
        return false;
    }

    bool ByteAlign() {
        const size_t rest = cursor_.Position() % kByteBits;
        return rest == 0u || SkipBits(kByteBits - rest);
    }

    bool Huffman(const AacRawBlockReader::Index& index, uint32_t& symbol) {
        uint32_t code = 0u;
        for (size_t length = 1u; length < index.by_length.size(); ++length) {
            uint32_t bit = 0u;
            if (!Read(1u, bit)) return false;
            code            = (code << 1u) | bit;
            const auto& row = index.by_length[length];
            const auto  it  = std::lower_bound(row.begin(), row.end(), code,
                                               [](const AacRawBlockReader::Entry& e, uint32_t c) { return e.code < c; });
            if (it != row.end() && it->code == code) {
                symbol = it->symbol;
                return true;
            }
        }
        return Fail("invalid Huffman codeword");
    }

    bool Elements() {
        for (;;) {
            uint32_t element = 0u, tag = 0u;
            if (!Read(kElementBits, element)) return false;
            if (element == kEnd) return ByteAlign();
            if (!Read(kTagBits, tag)) return false;
            bool ok = false;
            if (element == kSce || element == kLfe) {
                IcsInfo   info;
                BandBooks books{};
                ok = Ics(false, info, books);
            } else if (element == kCpe) {
                ok = ChannelPair();
            } else if (element == kCce) {
                ok = Coupling();
            } else if (element == kDse) {
                ok = DataStream();
            } else if (element == kPce) {
                ok = ProgramConfig();
            } else if (element == kFil) {
                ok = Fill(tag);
            }
            if (!ok) return false;
        }
    }

    bool Info(IcsInfo& info) {
        uint32_t reserved = 0u, sequence = 0u, shape = 0u;
        if (!Read(1u, reserved) || !Read(2u, sequence) || !Read(1u, shape)) return false;
        info               = IcsInfo{};
        info.short_windows = sequence == kEightShortSequence;
        if (info.short_windows) {
            if (!Read(4u, info.max_sfb)) return false;
            for (uint32_t i = 0u; i < kGroupingBits; ++i) {
                uint32_t same = 0u;
                if (!Read(1u, same)) return false;
                if (same != 0u) {
                    ++info.group_len[info.groups - 1u];
                } else {
                    info.group_len[info.groups++] = 1u;
                }
            }
            info.bands = reader_.ShortBands();
        } else {
            uint32_t predictor = 0u;
            if (!Read(6u, info.max_sfb) || !Read(1u, predictor)) return false;
            if (predictor != 0u) return Fail("prediction data in AAC LC");
            info.bands = reader_.LongBands();
        }
        if (info.max_sfb > info.bands.bands) return Fail("max_sfb above the band count");
        return true;
    }

    bool Sections(const IcsInfo& info, BandBooks& books) {
        const uint32_t bits   = info.short_windows ? 3u : 5u;
        const uint32_t escape = (1u << bits) - 1u;
        for (uint32_t g = 0u; g < info.groups; ++g) {
            uint32_t k = 0u;
            while (k < info.max_sfb) {
                uint32_t book = 0u, step = 0u, end = k;
                if (!Read(4u, book)) return false;
                if (book == kReservedBook) return Fail("reserved codebook");
                do {
                    if (!Read(bits, step)) return false;
                    end += step;
                    if (end > info.max_sfb) return Fail("section past max_sfb");
                } while (step == escape);
                for (; k < end; ++k) books[g * info.max_sfb + k] = static_cast<uint8_t>(book);
            }
        }
        return true;
    }

    bool Scalefactors(const IcsInfo& info, const BandBooks& books) {
        bool     noise_first = true;
        uint32_t value       = 0u;
        for (uint32_t g = 0u; g < info.groups; ++g) {
            for (uint32_t sfb = 0u; sfb < info.max_sfb; ++sfb) {
                const uint32_t book = books[g * info.max_sfb + sfb];
                if (book == kZeroBook) continue;
                if (book == kNoiseBook && noise_first) {
                    noise_first = false;
                    if (!Read(kNoisePcmBits, value)) return false;
                    continue;
                }
                if (!Huffman(reader_.Scalefactor(), value)) return false;
            }
        }
        return true;
    }

    bool Pulses(const IcsInfo& info) {
        if (info.short_windows) return Fail("pulse data in a short window sequence");
        uint32_t count = 0u, start = 0u;
        if (!Read(2u, count) || !Read(6u, start)) return false;
        if (start >= info.bands.bands) return Fail("pulse start band out of range");
        uint32_t       position = info.bands.offsets[start];
        const uint32_t limit    = info.bands.offsets[info.bands.bands];
        for (uint32_t i = 0u; i <= count; ++i) {
            uint32_t offset = 0u, amplitude = 0u;
            if (!Read(5u, offset) || !Read(4u, amplitude)) return false;
            position += offset;
            if (position >= limit) return Fail("pulse position out of range");
        }
        return true;
    }

    bool Tns(const IcsInfo& info) {
        const uint32_t windows     = info.short_windows ? kShortWindows : 1u;
        const uint32_t filter_bits = info.short_windows ? 1u : 2u;
        const uint32_t length_bits = info.short_windows ? 4u : 6u;
        const uint32_t order_bits  = info.short_windows ? 3u : 5u;
        const uint32_t max_order   = info.short_windows ? kShortTnsMaxOrder : kLongTnsMaxOrder;
        for (uint32_t w = 0u; w < windows; ++w) {
            uint32_t filters = 0u, resolution = 0u;
            if (!Read(filter_bits, filters)) return false;
            if (filters == 0u) continue;
            if (!Read(1u, resolution)) return false;
            for (uint32_t f = 0u; f < filters; ++f) {
                uint32_t length = 0u, order = 0u, direction = 0u, compress = 0u;
                if (!Read(length_bits, length) || !Read(order_bits, order)) return false;
                if (order > max_order) return Fail("TNS order above the maximum");
                if (order == 0u) continue;
                if (!Read(1u, direction) || !Read(1u, compress)) return false;
                if (!SkipBits(order * (resolution + 3u - compress))) return false;
            }
        }
        return true;
    }

    bool Escape() {
        uint32_t ones = 0u, bit = 0u;
        for (;;) {
            if (!Read(1u, bit)) return false;
            if (bit == 0u) break;
            if (++ones > kMaxEscapePrefix) return Fail("escape prefix above 8 bits");
        }
        return SkipBits(ones + kEscapeWordBase);
    }

    bool Spectrum(const IcsInfo& info, const BandBooks& books) {
        for (uint32_t g = 0u; g < info.groups; ++g) {
            for (uint32_t sfb = 0u; sfb < info.max_sfb; ++sfb) {
                const uint32_t book = books[g * info.max_sfb + sfb];
                if (book == kZeroBook || book >= kNoiseBook) continue;
                const uint32_t width     = info.bands.offsets[sfb + 1u] - info.bands.offsets[sfb];
                const uint32_t dimension = book < kFirstPairBook ? 4u : 2u;
                const uint32_t tuples    = info.group_len[g] * width / dimension;
                for (uint32_t t = 0u; t < tuples; ++t) {
                    uint32_t symbol = 0u;
                    if (!Huffman(reader_.Spectral(book), symbol)) return false;
                    if (!kUnsigned[book]) continue;
                    uint32_t nonzero = 0u, escapes = 0u;
                    for (uint32_t d = 0u; d < dimension; ++d) {
                        const uint32_t digit = symbol % kModulo[book];
                        symbol /= kModulo[book];
                        if (digit != 0u) ++nonzero;
                        if (book == kEscapeBook && digit == kEscapeValue) ++escapes;
                    }
                    if (!SkipBits(nonzero)) return false;
                    for (uint32_t e = 0u; e < escapes; ++e) {
                        if (!Escape()) return false;
                    }
                }
            }
        }
        return true;
    }

    bool Ics(bool common_window, IcsInfo& info, BandBooks& books) {
        uint32_t value = 0u;
        if (!Read(8u, value)) return false;
        if (!common_window && !Info(info)) return false;
        if (!Sections(info, books) || !Scalefactors(info, books)) return false;
        if (!Read(1u, value)) return false;
        if (value != 0u && !Pulses(info)) return false;
        if (!Read(1u, value)) return false;
        if (value != 0u && !Tns(info)) return false;
        if (!Read(1u, value)) return false;
        if (value != 0u) return Fail("gain control data in AAC LC");
        return Spectrum(info, books);
    }

    bool ChannelPair() {
        uint32_t common = 0u;
        if (!Read(1u, common)) return false;
        IcsInfo left, right;
        if (common != 0u) {
            uint32_t mask = 0u;
            if (!Info(left) || !Read(2u, mask)) return false;
            if (mask == kMsMaskReserved) return Fail("reserved ms_mask_present");
            if (mask == kMsMaskPerBand && !SkipBits(left.groups * left.max_sfb)) return false;
            right = left;
        }
        BandBooks books{};
        if (!Ics(common != 0u, left, books)) return false;
        books = BandBooks{};
        return Ics(common != 0u, right, books);
    }

    bool Coupling() {
        uint32_t switched = 0u, coupled = 0u, gains = 0u;
        if (!Read(1u, switched) || !Read(3u, coupled)) return false;
        uint32_t point = 2u * switched;
        for (uint32_t c = 0u; c <= coupled; ++c) {
            uint32_t pair = 0u, target = 0u, select = 0u;
            ++gains;
            if (!Read(1u, pair) || !Read(4u, target)) return false;
            if (pair == 0u) continue;
            if (!Read(2u, select)) return false;
            if (select == kCpeBothGains) ++gains;
        }
        uint32_t domain = 0u, sign = 0u, scale = 0u;
        if (!Read(1u, domain) || !Read(1u, sign) || !Read(2u, scale)) return false;
        point += (domain != 0u || (point >> 1u) != 0u) ? 1u : 0u;
        IcsInfo   info;
        BandBooks books{};
        if (!Ics(false, info, books)) return false;
        for (uint32_t c = 0u; c < gains; ++c) {
            bool     common_gain = true;
            uint32_t value       = 0u;
            if (c != 0u) {
                if (point != kAfterImdct) {
                    if (!Read(1u, value)) return false;
                    common_gain = value != 0u;
                }
                if (common_gain && !Huffman(reader_.Scalefactor(), value)) return false;
            }
            if (point == kAfterImdct || common_gain) continue;
            for (uint32_t g = 0u; g < info.groups; ++g) {
                for (uint32_t sfb = 0u; sfb < info.max_sfb; ++sfb) {
                    if (books[g * info.max_sfb + sfb] == kZeroBook) continue;
                    if (!Huffman(reader_.Scalefactor(), value)) return false;
                }
            }
        }
        return true;
    }

    bool DataStream() {
        uint32_t align = 0u, count = 0u;
        if (!Read(1u, align) || !Read(8u, count)) return false;
        if (count == kDseEscape) {
            uint32_t extra = 0u;
            if (!Read(8u, extra)) return false;
            count += extra;
        }
        if (align != 0u && !ByteAlign()) return false;
        return SkipBits(size_t(count) * kByteBits);
    }

    bool ProgramConfig() {
        uint32_t object = 0u, rate = 0u, front = 0u, side = 0u, back = 0u, lfe = 0u, assoc = 0u, cc = 0u;
        if (!Read(2u, object) || !Read(4u, rate) || !Read(4u, front) || !Read(4u, side) || !Read(4u, back) ||
            !Read(2u, lfe) || !Read(3u, assoc) || !Read(4u, cc)) {
            return false;
        }
        for (const uint32_t tag_bits : {4u, 4u, 3u}) {
            uint32_t present = 0u;
            if (!Read(1u, present)) return false;
            if (present != 0u && !SkipBits(tag_bits)) return false;
        }
        if (!SkipBits((front + side + back + cc) * 5u + (lfe + assoc) * 4u) || !ByteAlign()) return false;
        uint32_t comment = 0u;
        if (!Read(8u, comment)) return false;
        return SkipBits(size_t(comment) * kByteBits);
    }

    bool Fill(uint32_t count) {
        if (count == kFillEscape) {
            uint32_t extra = 0u;
            if (!Read(8u, extra)) return false;
            count += extra - 1u;
        }
        return SkipBits(size_t(count) * kByteBits);
    }

    const AacRawBlockReader& reader_;
    MsbBitCursor             cursor_;
    const char*              reason_ = nullptr;
};

}

AacRawBlockReader::AacRawBlockReader(AacBandLayout long_bands, AacBandLayout short_bands)
    : long_bands_(long_bands), short_bands_(short_bands), scalefactor_(Build(AacScalefactorBook())) {
    for (uint32_t book = 1u; book <= kAacSpectralBooks; ++book) spectral_[book - 1u] = Build(AacSpectralBook(book));
}

AacRawBlockReader::Index AacRawBlockReader::Build(const AacHuffmanBook& book) {
    Index   index;
    uint8_t longest = 0u;
    for (size_t i = 0; i < book.size; ++i) longest = std::max(longest, book.bits[i]);
    index.by_length.resize(size_t(longest) + 1u);
    for (size_t i = 0; i < book.size; ++i) {
        index.by_length[book.bits[i]].push_back(Entry{book.codes[i], static_cast<uint32_t>(i)});
    }
    for (std::vector<Entry>& row : index.by_length) {
        std::sort(row.begin(), row.end(), [](const Entry& a, const Entry& b) { return a.code < b.code; });
    }
    return index;
}

AacRawBlockMeasure AacRawBlockReader::Measure(const uint8_t* data, size_t bytes) const {
    BlockParser parser(*this, data, bytes);
    return parser.Run();
}

}
