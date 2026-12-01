#include "aac_band_layout.h"

#include <array>
#include <cstddef>

namespace cerfcore {

namespace {

constexpr std::array<uint16_t, 42> kLong96 = {
    0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96,
    108, 120, 132, 144, 156, 172, 188, 212, 240, 276, 320, 384, 448, 512, 576, 640, 704, 768, 832, 896,
    960, 1024,
};
constexpr std::array<uint16_t, 48> kLong64 = {
    0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 100,
    112, 124, 140, 156, 172, 192, 216, 240, 268, 304, 344, 384, 424, 464, 504, 544, 584, 624, 664, 704,
    744, 784, 824, 864, 904, 944, 984, 1024,
};
constexpr std::array<uint16_t, 50> kLong48 = {
    0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72, 80, 88, 96, 108, 120,
    132, 144, 160, 176, 196, 216, 240, 264, 292, 320, 352, 384, 416, 448, 480, 512, 544, 576, 608, 640,
    672, 704, 736, 768, 800, 832, 864, 896, 928, 1024,
};
constexpr std::array<uint16_t, 52> kLong32 = {
    0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72, 80, 88, 96, 108, 120,
    132, 144, 160, 176, 196, 216, 240, 264, 292, 320, 352, 384, 416, 448, 480, 512, 544, 576, 608, 640,
    672, 704, 736, 768, 800, 832, 864, 896, 928, 960, 992, 1024,
};
constexpr std::array<uint16_t, 48> kLong24 = {
    0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 52, 60, 68, 76, 84, 92, 100, 108,
    116, 124, 136, 148, 160, 172, 188, 204, 220, 240, 260, 284, 308, 336, 364, 396, 432, 468, 508, 552,
    600, 652, 704, 768, 832, 896, 960, 1024,
};
constexpr std::array<uint16_t, 44> kLong16 = {
    0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88, 100, 112, 124, 136, 148, 160, 172, 184,
    196, 212, 228, 244, 260, 280, 300, 320, 344, 368, 396, 424, 456, 492, 532, 572, 616, 664, 716, 772,
    832, 896, 960, 1024,
};
constexpr std::array<uint16_t, 41> kLong8 = {
    0, 12, 24, 36, 48, 60, 72, 84, 96, 108, 120, 132, 144, 156, 172, 188, 204, 220, 236, 252,
    268, 288, 308, 328, 348, 372, 396, 420, 448, 476, 508, 544, 580, 620, 664, 712, 764, 820, 880, 944,
    1024,
};
constexpr std::array<uint16_t, 13> kShort96 = {
    0, 4, 8, 12, 16, 20, 24, 32, 40, 48, 64, 92, 128,
};
constexpr std::array<uint16_t, 15> kShort48 = {
    0, 4, 8, 12, 16, 20, 28, 36, 44, 56, 68, 80, 96, 112, 128,
};
constexpr std::array<uint16_t, 16> kShort24 = {
    0, 4, 8, 12, 16, 20, 24, 28, 36, 44, 52, 64, 76, 92, 108, 128,
};
constexpr std::array<uint16_t, 16> kShort16 = {
    0, 4, 8, 12, 16, 20, 24, 28, 32, 40, 48, 60, 72, 88, 108, 128,
};
constexpr std::array<uint16_t, 16> kShort8 = {
    0, 4, 8, 12, 16, 20, 24, 28, 36, 44, 52, 60, 72, 88, 108, 128,
};

template <size_t N>
constexpr AacBandLayout Layout(const std::array<uint16_t, N>& offsets) {
    return AacBandLayout{offsets.data(), static_cast<uint32_t>(N - 1u)};
}

constexpr std::array<AacBandLayout, kAacSamplingIndexes> kLongBands = {
    Layout(kLong96), Layout(kLong96), Layout(kLong64), Layout(kLong48), Layout(kLong48), Layout(kLong32),
    Layout(kLong24), Layout(kLong24), Layout(kLong16), Layout(kLong16), Layout(kLong16), Layout(kLong8),
    Layout(kLong8),
};

constexpr std::array<AacBandLayout, kAacSamplingIndexes> kShortBands = {
    Layout(kShort96), Layout(kShort96), Layout(kShort96), Layout(kShort48), Layout(kShort48),
    Layout(kShort48), Layout(kShort24), Layout(kShort24), Layout(kShort16), Layout(kShort16),
    Layout(kShort16), Layout(kShort8),  Layout(kShort8),
};

}

AacBandLayout AacLongWindowBands(uint32_t sampling_index) { return kLongBands[sampling_index]; }

AacBandLayout AacShortWindowBands(uint32_t sampling_index) { return kShortBands[sampling_index]; }

}
