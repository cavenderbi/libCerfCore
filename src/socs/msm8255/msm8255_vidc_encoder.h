#pragma once

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;
struct H264Picture;

struct Msm8255VidcEncodeRegs {
    uint32_t std_sel    = 0u;
    uint32_t profile    = 0u;
    uint32_t width      = 0u;
    uint32_t height     = 0u;
    uint32_t mem_struct = 0u;
    uint32_t ext_start  = 0u;
    uint32_t ext_end    = 0u;
    uint32_t start_byte = 0u;
    uint32_t cur_y      = 0u;
    uint32_t cur_c      = 0u;
    uint32_t dpb_addr   = 0u;
    uint32_t dpb_size   = 0u;
    uint32_t i_period   = 0u;
    uint32_t entropy    = 0u;
    uint32_t deblocking = 0u;
    uint32_t rc_config  = 0u;
    uint32_t p_qp       = 0u;
    uint32_t mslice_enable   = 0u;
    uint32_t mslice_sel      = 0u;
    uint32_t mslice_mb       = 0u;
    uint32_t mslice_byte     = 0u;
    uint32_t cir             = 0u;
    uint32_t ext_control     = 0u;
    uint32_t param_change    = 0u;
    uint32_t metadata_enable = 0u;
    uint32_t metadata_input  = 0u;
};

struct Msm8255VidcEncodeResult {
    uint32_t bytes            = 0u;
    uint32_t needed           = 0u;
    uint32_t frame_type       = 0u;
    bool     buffer_full      = false;
    bool     metadata_written = false;
};

inline constexpr uint32_t kMsm8255VidcChannels = 4u;

class Msm8255VidcEncoder : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    Msm8255VidcEncodeResult InitCodec(uint32_t channel, const Msm8255VidcEncodeRegs& regs);
    Msm8255VidcEncodeResult EncodeFrame(uint32_t channel, const Msm8255VidcEncodeRegs& regs);
    void                    EndChannel(uint32_t channel);
    void                    Reset();

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    struct Session {
        uint32_t frames_since_idr = 0u;
        uint32_t idr_pic_id       = 0u;
        uint32_t refresh_next     = 0u;
        bool     open             = false;
    };

    void RequireStream(const Msm8255VidcEncodeRegs& regs, uint32_t mb_count) const;
    void RequireControls(const Msm8255VidcEncodeRegs& regs, uint32_t mb_count) const;
    void ReadNv12Input(const Msm8255VidcEncodeRegs& regs, H264Picture& pic) const;
    bool WriteOutput(const Msm8255VidcEncodeRegs& regs, const std::vector<uint8_t>& bytes);
    void WriteSliceMetadata(const Msm8255VidcEncodeRegs& regs, const std::vector<uint32_t>& slice_bytes);

    std::array<Session, kMsm8255VidcChannels> sessions_{};
};

}
