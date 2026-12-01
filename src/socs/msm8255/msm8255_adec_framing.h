#pragma once

#include "msm8255_aac_pseudo_raw.h"
#include "msm8255_aac_raw_blocks.h"
#include "msm8255_adsp_streams.h"
#include "msm8255_wma_pro_repacketizer.h"
#include "msm8255_wma_superframes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

struct Msm8255AdecFramingError {
    const char* framing = nullptr;
    uint32_t    code    = 0;
};

class Msm8255AdecFraming {
public:
    bool Configure(const Msm8255AdspStream& stream, uint32_t block_align, bool reset);
    void Off() { kind_ = Kind::kNone; }
    void Clear();

    std::optional<Msm8255AdecFramingError> Push(const uint8_t* data, size_t bytes,
                                                std::vector<std::vector<uint8_t>>& packets);
    void Finish(std::vector<std::vector<uint8_t>>& packets);

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    enum class Kind : uint32_t {
        kNone,
        kWmaPro,
        kWmaV2,
        kAacPseudoRaw,
        kAacRaw,
    };

    Kind                      kind_ = Kind::kNone;
    Msm8255WmaProRepacketizer wma_pro_;
    Msm8255WmaSuperframes     wma_v2_;
    Msm8255AacPseudoRaw       aac_pseudo_raw_;
    Msm8255AacRawBlocks       aac_raw_;
};

}
