#pragma once

#include <array>
#include <cstdint>

namespace cerfcore {

class MsbBitWriter;

class H264CabacEngine {
public:
    explicit H264CabacEngine(MsbBitWriter& out) : out_(out) {}

    void InitContexts(bool intra_slice, uint32_t cabac_init_idc, uint32_t slice_qp);
    void InitEncoder();
    void EncodeDecision(uint32_t ctx_idx, uint32_t bin);
    void EncodeTerminate(uint32_t bin);

private:
    static constexpr uint32_t kContextCount = 89u;

    struct Context {
        uint8_t state = 0;
        uint8_t mps   = 0;
    };

    void RenormE();
    void PutBit(uint32_t bit);
    void EncodeFlush();

    MsbBitWriter&                     out_;
    std::array<Context, kContextCount> contexts_{};
    uint32_t                          low_         = 0;
    uint32_t                          range_       = 0;
    uint32_t                          outstanding_ = 0;
    bool                              first_bit_   = true;
};

}
