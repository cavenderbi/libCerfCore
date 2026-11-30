#include "h264_cabac_engine.h"

#include "../core/msb_bit_writer.h"

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint32_t kMaxSliceQp       = 51u;
constexpr int      kMinPreCtxState   = 1;
constexpr int      kMaxPreCtxState   = 126;
constexpr int      kMpsOneStateBase  = 64;
constexpr int      kMaxMpsZeroState  = 63;
constexpr uint8_t  kMaxAdaptiveState = 62u;
constexpr uint32_t kRangeInit        = 0x1FEu;
constexpr uint32_t kRangeHalf        = 0x100u;
constexpr uint32_t kLowHalf          = 0x100u;
constexpr uint32_t kLowTop           = 0x200u;
constexpr uint32_t kTerminateRange   = 2u;

struct InitValues {
    uint8_t ctx;
    bool    inter_only;
    int8_t  m[4];
    int8_t  n[4];
};

constexpr InitValues kInitValues[] = {
    {3, false, {20, 20, 20, 20}, {-15, -15, -15, -15}},
    {4, false, {2, 2, 2, 2}, {54, 54, 54, 54}},
    {5, false, {3, 3, 3, 3}, {74, 74, 74, 74}},
    {6, false, {-28, -28, -28, -28}, {127, 127, 127, 127}},
    {7, false, {-23, -23, -23, -23}, {104, 104, 104, 104}},
    {8, false, {-6, -6, -6, -6}, {53, 53, 53, 53}},
    {9, false, {-1, -1, -1, -1}, {54, 54, 54, 54}},
    {10, false, {7, 7, 7, 7}, {51, 51, 51, 51}},
    {11, true, {0, 23, 22, 29}, {0, 33, 25, 16}},
    {12, true, {0, 23, 34, 25}, {0, 2, 0, 0}},
    {13, true, {0, 21, 16, 14}, {0, 0, 0, 0}},
    {14, true, {0, 1, -2, -10}, {0, 9, 9, 51}},
    {15, true, {0, 0, 4, -3}, {0, 49, 41, 62}},
    {16, true, {0, -37, -29, -27}, {0, 118, 118, 99}},
    {17, true, {0, 5, 2, 26}, {0, 57, 65, 16}},
    {18, true, {0, -13, -6, -4}, {0, 78, 71, 85}},
    {19, true, {0, -11, -13, -24}, {0, 65, 79, 102}},
    {20, true, {0, 1, 5, 5}, {0, 62, 52, 57}},
    {60, false, {0, 0, 0, 0}, {41, 41, 41, 41}},
    {61, false, {0, 0, 0, 0}, {63, 63, 63, 63}},
    {62, false, {0, 0, 0, 0}, {63, 63, 63, 63}},
    {63, false, {0, 0, 0, 0}, {63, 63, 63, 63}},
    {64, false, {-9, -9, -9, -9}, {83, 83, 83, 83}},
    {65, false, {4, 4, 4, 4}, {86, 86, 86, 86}},
    {66, false, {0, 0, 0, 0}, {97, 97, 97, 97}},
    {67, false, {-7, -7, -7, -7}, {72, 72, 72, 72}},
    {85, false, {-17, -7, 0, 11}, {123, 92, 80, 80}},
    {86, false, {-12, -5, -5, 5}, {115, 89, 89, 76}},
    {87, false, {-16, -7, -7, 2}, {122, 96, 94, 84}},
    {88, false, {-11, -13, -4, 5}, {115, 108, 92, 78}},
};

constexpr uint8_t kRangeTabLps[64][4] = {
    {128, 176, 208, 240}, {128, 167, 197, 227}, {128, 158, 187, 216}, {123, 150, 178, 205},
    {116, 142, 169, 195}, {111, 135, 160, 185}, {105, 128, 152, 175}, {100, 122, 144, 166},
    {95, 116, 137, 158},  {90, 110, 130, 150},  {85, 104, 123, 142},  {81, 99, 117, 135},
    {77, 94, 111, 128},   {73, 89, 105, 122},   {69, 85, 100, 116},   {66, 80, 95, 110},
    {62, 76, 90, 104},    {59, 72, 86, 99},     {56, 69, 81, 94},     {53, 65, 77, 89},
    {51, 62, 73, 85},     {48, 59, 69, 80},     {46, 56, 66, 76},     {43, 53, 63, 72},
    {41, 50, 59, 69},     {39, 48, 56, 65},     {37, 45, 54, 62},     {35, 43, 51, 59},
    {33, 41, 48, 56},     {32, 39, 46, 53},     {30, 37, 43, 50},     {29, 35, 41, 48},
    {27, 33, 39, 45},     {26, 31, 37, 43},     {24, 30, 35, 41},     {23, 28, 33, 39},
    {22, 27, 32, 37},     {21, 26, 30, 35},     {20, 24, 29, 33},     {19, 23, 27, 31},
    {18, 22, 26, 30},     {17, 21, 25, 28},     {16, 20, 23, 27},     {15, 19, 22, 25},
    {14, 18, 21, 24},     {14, 17, 20, 23},     {13, 16, 19, 22},     {12, 15, 18, 21},
    {12, 14, 17, 20},     {11, 14, 16, 19},     {11, 13, 15, 18},     {10, 12, 15, 17},
    {10, 12, 14, 16},     {9, 11, 13, 15},      {9, 11, 12, 14},      {8, 10, 12, 14},
    {8, 9, 11, 13},       {7, 9, 11, 12},       {7, 9, 10, 12},       {7, 8, 10, 11},
    {6, 8, 9, 11},        {6, 7, 9, 10},        {6, 7, 8, 9},         {2, 2, 2, 2},
};

constexpr uint8_t kTransIdxLps[64] = {
    0,  0,  1,  2,  2,  4,  4,  5,  6,  7,  8,  9,  9,  11, 11, 12, 13, 13, 15, 15, 16, 16,
    18, 18, 19, 19, 21, 21, 22, 22, 23, 24, 24, 25, 26, 26, 27, 27, 28, 29, 29, 30, 30, 30,
    31, 32, 32, 33, 33, 33, 34, 34, 35, 35, 35, 36, 36, 36, 37, 37, 37, 38, 38, 63,
};

}

void H264CabacEngine::InitContexts(bool intra_slice, uint32_t cabac_init_idc, uint32_t slice_qp) {
    const uint32_t column = intra_slice ? 0u : cabac_init_idc + 1u;
    const int      qp     = static_cast<int>(std::min(slice_qp, kMaxSliceQp));
    for (const InitValues& v : kInitValues) {
        if (intra_slice && v.inter_only) continue;
        const int pre = std::clamp(((v.m[column] * qp) >> 4) + v.n[column], kMinPreCtxState, kMaxPreCtxState);
        Context&  c   = contexts_[v.ctx];
        if (pre <= kMaxMpsZeroState) {
            c.state = static_cast<uint8_t>(kMaxMpsZeroState - pre);
            c.mps   = 0u;
        } else {
            c.state = static_cast<uint8_t>(pre - kMpsOneStateBase);
            c.mps   = 1u;
        }
    }
}

void H264CabacEngine::InitEncoder() {
    low_         = 0u;
    range_       = kRangeInit;
    first_bit_   = true;
    outstanding_ = 0u;
}

void H264CabacEngine::EncodeDecision(uint32_t ctx_idx, uint32_t bin) {
    Context&       c   = contexts_[ctx_idx];
    const uint32_t lps = kRangeTabLps[c.state][(range_ >> 6) & 3u];
    range_ -= lps;
    if (bin != c.mps) {
        low_ += range_;
        range_ = lps;
        if (c.state == 0u) c.mps = static_cast<uint8_t>(1u - c.mps);
        c.state = kTransIdxLps[c.state];
    } else if (c.state < kMaxAdaptiveState) {
        ++c.state;
    }
    RenormE();
}

void H264CabacEngine::EncodeTerminate(uint32_t bin) {
    range_ -= kTerminateRange;
    if (bin != 0u) {
        low_ += range_;
        EncodeFlush();
    } else {
        RenormE();
    }
}

void H264CabacEngine::RenormE() {
    while (range_ < kRangeHalf) {
        if (low_ < kLowHalf) {
            PutBit(0u);
        } else if (low_ >= kLowTop) {
            low_ -= kLowTop;
            PutBit(1u);
        } else {
            low_ -= kLowHalf;
            ++outstanding_;
        }
        range_ <<= 1;
        low_ <<= 1;
    }
}

void H264CabacEngine::PutBit(uint32_t bit) {
    if (first_bit_) {
        first_bit_ = false;
    } else {
        out_.Put(bit, 1u);
    }
    for (; outstanding_ > 0u; --outstanding_) out_.Put(1u - bit, 1u);
}

void H264CabacEngine::EncodeFlush() {
    range_ = kTerminateRange;
    RenormE();
    PutBit((low_ >> 9) & 1u);
    out_.Put(((low_ >> 7) & 3u) | 1u, 2u);
}

}
